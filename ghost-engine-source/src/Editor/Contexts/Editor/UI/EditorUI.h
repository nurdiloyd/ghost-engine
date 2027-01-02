#pragma once


#include "Contexts/Editor/UI/CommandPalette.h"
#include "Contexts/Editor/UI/Scenes/ExportScene/EditorUIExportScene.h"
#include "Contexts/Editor/UI/Scenes/HomeScene/EditorUIHomeScene.h"
#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"
#include "Contexts/Editor/UI/Scenes/ShellScene/EditorUIShellScene.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Services/AgentOverlay.h"

enum class EditorScene {
    Home,    // new project / saved projects; the app opens on it
    Project, // the editor, with a project open
    Export,  // the active project's build command, while it runs
    Shell    // the window's shell: its tabs' pictures, and no project ever
};

#include <string>
#include <vector>
#include <atomic>
#include <mutex>
#include <condition_variable>

class EditorUI {
    friend class EditorUIProjectScene;
    friend class EditorUIHomeScene;
    friend class EditorUIExportScene;
public:
    EditorUI();
    ~EditorUI();
    void Render();
    // The layer drawn over a finished frame, after any screenshot has been
    // read from it: the glow along the window's edges while an agent drives,
    // the status dot and the agent's pointer.
    void DrawOverlay();
    void* GetWindow() const { return window; }
    EditorUIProjectScene& GetProjectScene() { return projectScene; }
    EditorUIHomeScene& GetHomeScene() { return homeScene; }
    EditorUIExportScene& GetExportScene() { return exportScene; }
    // Whether the frame just drawn left the game's picture out
    // (EditorUIProjectScene::IsGamePictureLeftOut).
    bool IsGamePictureLeftOut() const
    {
        return activeSceneType == EditorScene::Project && projectScene.IsGamePictureLeftOut();
    }
    void SetScene(EditorScene scene)
    { 
        activeSceneType = scene;
        switch (scene)
        {
        case EditorScene::Home:
            activeScene = &homeScene;
            break;
        case EditorScene::Project:
            activeScene = &projectScene;
            break;
        case EditorScene::Export:
            activeScene = &exportScene;
            break;
        case EditorScene::Shell:
            activeScene = &shellScene;
            break;
        }
    }
private:
    void* window;
    AEditorUIScene* activeScene;
    // The editor's one command palette, which Home and the editor each draw
    // over themselves. Before the scenes: the editor's scene hands it the key
    // bindings as it is made.
    CommandPalette commandPalette;
    EditorUIProjectScene projectScene;
    EditorUIHomeScene homeScene;
    EditorUIExportScene exportScene;
    EditorUIShellScene shellScene;
    EditorScene activeSceneType = EditorScene::Home;
    UIService* uiSvc;
    // Starts a drag of the window from a press on the top bar, and keeps that
    // press from every button for as long as it is held: a popup's dim would
    // otherwise take its release, outside the popup, as a click to close it.
    // While a popup is up the press is held back instead, until it tells
    // which it is: one that moves or is held becomes the window's drag, and
    // one let go of before either is handed on as a click, which the popup's
    // dim takes to close it.
    void OperateDrag(int win_w, bool& leftDown, bool& wasLeftDown);
    bool isWindowDragHeld = false;
    bool isBarPressUndecided = false;
    double barPressX = 0.0;
    double barPressY = 0.0;
    float barPressHeldSeconds = 0.0f;
    // The click a let-go press is handed on as: down for one frame, then up
    // for the next, since BendGUI triggers on a release it saw pressed.
    int barClickFramesLeft = 0;
    static constexpr float kBarDragDistance = 4.0f;
    static constexpr float kBarDragHoldSeconds = 0.3f;
    // The glow along the window's edges and the agent's pointer, drawn by
    // DrawOverlay (the runtime's, which a player draws as well).
    AgentOverlay agentOverlay;
    // The status dot in the window's bottom-left corner, on every screen:
    // green while a Claude session is connected through MCP (ghost-mcp.py
    // asked within AgentServer::McpPresenceSeconds), amber while the agent
    // server listens with none, red when it could not listen. Hovered, it
    // says so in words. Drawn after a screenshot is read, as the glow is, so
    // whether an agent is connected never changes a pixel an agent measures.
    // Not drawn by a build without an agent server.
    void DrawAgentStatus(int windowWidth, int windowHeight);
    // What the whole window takes of the machine, its tabs' processes and its
    // own (TabService::WindowUsage), in the window's bottom-right corner on
    // every screen: the mirror of the dot and its label. Drawn with the dot,
    // after a screenshot is read, for the dot's reason.
    void DrawUsage(int windowWidth, int windowHeight);
    // The dot is also a button, though nothing of it is drawn: a click on it
    // opens the command palette, on Home and in a project. In the frame, not
    // the overlay, which takes no input; left out while a popup is up, whose
    // dim a click outside it closes — `wasModalOpen` is whether one was up as
    // the frame began, so a click on the dot that closes the palette does not
    // also open it again in the same frame.
    void DrawAgentStatusButton(int windowWidth, int windowHeight, bool wasModalOpen);
    // The native window's background and its system parts kept in the
    // theme's background and appearance, each frame they differ from what
    // the window was last given.
    void SyncNativeWindowColors();
    // The window's own buttons on the line the top bar's buttons are, moved
    // only when that line moved (EditorUIProjectScene::TopBarCentre).
    void SyncWindowButtons();
    // Windows: the minimise, maximise and close buttons, drawn by the editor
    // at the top bar's right end on every screen, since it has taken the
    // system's title bar off (BendGUI::UseOwnTitleBar), in a layer of their
    // own over any popup, as macOS keeps its own over everything. Nothing
    // where the system draws them.
    void DrawWindowControls(int windowWidth);
    // THE TAB STRIP (editor-tabs.md M4): a row of its own above the top bar
    // on every screen, each tab's title and marks (a build running or
    // failed, playing, an agent driving, ended, not responding), its close
    // button, drag to reorder,
    // and + at the end. Every action is a command (TabService's), run as a
    // click or a key runs one. In a layer of its own, as the window's buttons.
    void DrawTabStrip(int windowWidth);
    // The strip's bottom edge: a stroke in the border's colour across the
    // window, under the tabs and the window's own buttons alike, drawn after
    // those buttons since a hovered one is filled down to the strip's bottom.
    void DrawTabStripEdge(int windowWidth);
    // Ctrl+T, Ctrl+W, Ctrl+Tab, Ctrl+Shift+Tab and Ctrl+1 to 9 (Cmd on a
    // Mac), read here so Home has them as the editor does.
    void ReadTabKeys();
    // Their keys said beside the tab commands, in a tab as in the shell: the
    // command palette shows them wherever it is opened.
    void LabelTabKeys();
    // The shell's: the window told to every tab, and the user's hand handed
    // to the one in front (ShellView).
    void TellTabsTheWindow(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight,
                           bool leftDown, bool middleDown, bool rightDown);
    // Which of them a press that is still held began on: the strip keeps a
    // press that began on it, and a tab one that began on its picture.
    bool isPressTheTabs = false;
    bool wasAnyButtonDown = false;
    bool isCursorCapturedForTab = false;
    // The window's close while a tab is busy (Q3), and a tab's notice.
    void DrawTabQuestion(int windowWidth, int windowHeight);
    long tabDragProcess = 0;
    float tabDragStartX = 0.0f;
    bool isTabDragging = false;
    std::vector<bool> wasTabKeyDown;
    // Whether a point, in window points, is the top bar's empty part, which
    // the system drags the window by on Windows: the strip above the bar and
    // what the screen calls its drag area, less every button and field drawn
    // there.
    bool IsWindowCaption(float x, float y) const;
    float windowButtonsCentre = -1.0f;
    // The system's appearance handed to the theme, at boot and each frame,
    // so a theme set to System turns with it while the editor is open.
    void FollowSystemAppearance();
    std::string nativeWindowColors;

public:
    // The dot, and its centre: its edge Theme::WindowPadding() from the
    // window's left and bottom edges, as far as the editor's cards stand from
    // them.
    static constexpr float kAgentStatusDotSize = 10.0f;
    static float AgentStatusDotCentre() { return Theme::WindowPadding() + kAgentStatusDotSize / 2.0f; }
    // The square in the window's bottom-left corner the dot sits in, which is
    // its button and its hover area: the dot and Theme::PanelGap beyond it,
    // as far as one card stands from the next, so the Game view's frame,
    // which ends where the square begins (EditorUIProjectScene::
    // FrameBottomMargin), stands that far above the dot. The editor keeps it
    // out of the viewport (SetViewportCovers). While a popup is up it is
    // neither a button nor hovered, and the dot is drawn dimmed as the window
    // behind the popup is.
    static float AgentStatusSize() { return Theme::WindowPadding() + kAgentStatusDotSize + Theme::PanelGap; }
    // The size of what the bottom corners say: the dot's label, the usage, the
    // Game view's frame rate.
    static constexpr float kCornerTextScale = 0.36f;
    // How much of the corner the usage takes, with the gap to whatever stands
    // left of it (the Game view's frame rate); 0 until it is known. By how
    // many digits it has and not which, so what is beside it stands still
    // while the numbers change.
    static float UsageTextWidth();

private:
};
