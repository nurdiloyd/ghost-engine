#pragma once

#include "Contexts/Editor/UI/ColorField.h"
#include "Contexts/Editor/UI/Scenes/AEditorUIScene.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <map>
#include <string>

class EditorUI;
class UIService;

// The home screen: start a new project of any kind this build can open, or
// reopen or delete a saved one. The editor's Home button returns here after
// parking the active project in the list.
class EditorUIHomeScene : public AEditorUIScene
{
public:
    EditorUIHomeScene(EditorUI& in_ui);
    // Home itself, and the editor's command palette over it while it is open.
    void DrawScene(int windowWidth, int windowHeight) override;
    bool CanDragWindow(int windowWidth) override;
    bool IsOverWindowDragArea(double pointerX, double pointerY, int windowWidth, float stripHeight) override;
    bool IsModalOpen() const override;
    // Where Home begins: under the tab strip when a window's shell draws it
    // (editor-tabs-shell.md D10), else at the top of what it draws.
    static float ContentTop();

    // What the settings button in Home's top-right corner and the
    // show_home_settings command do: open the settings popup, from the next
    // frame on.
    void OpenSettings();
    bool IsSettingsOpen() const { return isSettingsOpen; }

    // What a colour's swatch in the settings popup and the show_color_picker
    // command do: open the popup if it is not, scroll the colour's row into
    // view and open the colour picker card beside its swatch, from the next
    // frame on. False when Theme::AllColors has no colour by that name.
    bool OpenColorPicker(const std::string& colorName);
    // The colour the picker card edits, or "" while it is closed.
    const std::string& PickedColorName() const { return colorField.OpenId(); }

    // What the Credits' buttons at the foot of the settings popup and the
    // open_credit command do. Notices opens THIRD_PARTY_NOTICES.txt in the
    // system's text viewer; the editor's icons are its own and ask no credit.
    // False, with the reason, when the system would not open it.
    enum class Credit
    {
        Notices
    };
    bool OpenCredit(Credit credit, std::string& outReason);

    // What a project row's delete button and the delete_project command do:
    // ask first, in a card over Home, whether the project in that directory
    // goes to the Trash. Nothing is deleted until the card's Delete is
    // pressed. False when no listed project is in that directory.
    bool AskToDeleteProject(const std::string& projectDirectory);
    bool IsDeleteCardOpen() const { return !projectDirectoryToDelete.empty(); }

    // Whether a project is open in another editor (editor-tabs.md D6): a tab
    // of this window is shown instead, and another window's is said in a
    // notice. True when it is, and it is not to be opened here.
    bool IsOpenElsewhere(const std::string& directory);
    // What Home's Open Project button and the show_open_project_dialog
    // command do: show the system's folder picker
    // (LocalDataService::BeginChoosingFolder), which never stops the frame.
    // The folder chosen there is opened on a later frame as a row opens its
    // project; one holding no project.json is not, and the button says so for
    // a few seconds. False, with the reason, when the picker could not be
    // shown (one is already up).
    bool ChooseProjectToOpen(std::string& outReason);

    // The project rows as the list last drew them (project-flow.md M3 b):
    // each one's title, directory, rectangle, and, for a project open in a
    // tab of this window, its map's sum ("flow": ring, summary, waiting,
    // failed, that tab's pid), drawn on the row as a dot and the map's line.
    const nlohmann::json& DrawnRows() const { return drawnRows; }

private:
    // The title, New Project and Open Project side by side, and the project
    // list.
    void DrawHome(int windowWidth, int windowHeight);

    // Leave for the editor with whatever project is active. One door for every
    // kind: the active project's kind decides what ends up in the viewport.
    // A folder picker still up is closed: its answer is Home's.
    void EnterProject();

    // The saved projects, scrolled in the window's column from scrollTop down;
    // the row to open, if one was clicked, comes back in outProjectToOpen.
    void DrawProjectList(float columnX, float columnWidth, float listY, float scrollTop, float scrollHeight,
                         float rowHeight, float rowGap, float listBottomPadding, int& outProjectToOpen);

    // The folder the picker answered with, if it has: opened, and entered,
    // when it is a project. True when a project was entered.
    bool OpenChosenFolder();

    // The settings button, in the top-right corner where the window's drag
    // strip is, drawn as the editor's top-bar buttons are.
    void DrawSettingsButton(int windowWidth);

    // The settings popup: the colours the editor draws with, every one of
    // Theme::AllColors with its swatch, its name and its hex, under its group,
    // under them the stroke widths (Theme::AllStrokes), the corner radii
    // (Theme::AllRadii) and their smoothing (Theme::CornerSmoothing, 0 to
    // 1), the button heights (Theme::AllHeights) and the spacings
    // (Theme::AllSpacings), each typed in points, and last the Credits
    // (OpenCredit).
    // A colour is a ColorField: its swatch opens the picker card, which holds
    // its hex, drawn as it is dragged or typed and written to
    // Constants::ThemeFile() when the drag or the hex lets go; Default puts
    // one back, Reset all every one. Closed by Close, Escape or a click
    // outside it; Escape or a click outside the picker card closes the card
    // first.
    void DrawSettingsPopup(int windowWidth, int windowHeight);
    void SaveThemeColors();

    // The "are you sure" card for projectDirectoryToDelete: a small card just
    // left of its row's delete button, asking whether it goes to the Trash,
    // with a Delete button. Escape or a click outside it closes it and keeps
    // the project.
    void DrawDeleteCard(int windowWidth, int windowHeight);

    float projectListScrollY = 0.0f;
    // Cmd+K, followed every frame — also while the palette is up — so the press
    // that closed it is not taken for a new one the frame after.
    bool wasPaletteKeyDown = false;

    bool isSettingsOpen = false;
    bool isSettingsButtonHovered = false;
    // Escape, followed so the press that is still held when the popup opens
    // is not taken for one that closes it.
    bool wasEscapeDown = false;
    float settingsScrollY = 0.0f;
    // Each field, by its name: kept here so a field being typed into keeps
    // what was typed from frame to frame.
    std::map<std::string, std::string> strokeBuffers;
    std::map<std::string, std::string> radiusBuffers;
    std::string cornerSmoothingBuffer;
    std::map<std::string, std::string> heightBuffers;
    std::map<std::string, std::string> spacingBuffers;
    // The colour, stroke ("stroke:" and its name), radius ("radius:"), height
    // ("height:") or spacing ("spacing:") whose field was being typed into
    // last frame, or "".
    std::string lastEditedColorName;

    // The colours' swatches and the picker card one of them opens, by the
    // colour's Theme name. The card stands just left of its swatch, wherever
    // the list is scrolled to, and closes when the swatch leaves the list.
    ColorField colorField{"home.color-picker"};
    // Opened by name (show_color_picker): the row is scrolled into view the
    // next time the list is drawn.
    bool isScrollingToPickedColor = false;

    // The project the delete card asks about, by its directory, or "" while
    // the card is closed.
    std::string projectDirectoryToDelete;
    // Where the card points: its row's delete button, as the list drew it
    // last frame — its left edge and its middle. The window's middle until the
    // list has drawn it.
    float deleteAnchorLeft = -1.0f;
    float deleteAnchorCenterY = -1.0f;

    // Why the last folder chosen with Open Project did not open, drawn on the
    // button in place of its label until openFailureUntil (Time::TotalTime's
    // seconds), or "".
    std::string openFailure;
    float openFailureUntil = 0.0f;

    nlohmann::json drawnRows = nlohmann::json::array();

    // Whether each project's game can be opened, by directory, asked of the

    // disk (a stat, the module's file) at most every two seconds a row

    // rather than every frame (editor-performance.md M4 (4), C6).

    struct OpenableRow

    {

        bool canOpen = false;

        std::chrono::steady_clock::time_point askedAt;

    };

    std::map<std::string, OpenableRow> openableRows;
};
