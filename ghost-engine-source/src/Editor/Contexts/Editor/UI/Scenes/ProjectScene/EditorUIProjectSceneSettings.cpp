// The project's settings: the Project Settings popup, where the game's name,
// version, company and icon are changed and what its dev and prod exports hold
// is shown, and its two commands, show_project_settings and
// set_project_settings. What they change is the manifest
// (ProjectService::ChangeGameSettings), and an export reads it.
#include "Contexts/Editor/UI/Scenes/ProjectScene/EditorUIProjectScene.h"

#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/Builder/ExportSettings.h"
#include "Contexts/Editor/Builder/IconFile.h"
#include "Contexts/Editor/Services/ProjectService.h"
#include "Contexts/Editor/Tabs/TabService.h"
#include "Contexts/Editor/UI/EditorUI.h"
#include "Contexts/Editor/UI/Scenes/ExportScene/EditorUIExportScene.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Input.h"

#include <glad/glad.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

namespace
{
    // The icon at the sizes a player meets it: Explorer's, the taskbar's and
    // the title bar's.
    const int kIconSizes[] = {64, 32, 16};

    const char* const kIconNote =
        "An .ico as it is, or a PNG or JPEG made into one: square, 256 pixels or more. Windows exports wear it.";

    std::string CutToWidth(std::string text, float width, float scale)
    {
        if (BendGUI::GetTextWidth(text, scale) <= width)
        {
            return text;
        }
        while (!text.empty() && BendGUI::GetTextWidth(text + "...", scale) > width)
        {
            // Never inside a character.
            do
            {
                text.pop_back();
            } while (!text.empty() && (static_cast<unsigned char>(text.back()) & 0xC0) == 0x80);
        }
        return text + "...";
    }

    // The number typed: none for an empty field, false for anything that is
    // not a whole number from 1.
    bool ReadVersion(const std::string& text, int& outVersion)
    {
        outVersion = 0;
        if (text.empty())
        {
            return true;
        }
        long long version = 0;
        for (char character : text)
        {
            if (character < '0' || character > '9')
            {
                return false;
            }
            version = version * 10 + (character - '0');
            if (version > (std::numeric_limits<int>::max)())
            {
                return false;
            }
        }
        outVersion = static_cast<int>(version);
        return version >= 1;
    }

    nlohmann::json SettingsJson(const ProjectService::GameSettings& settings)
    {
        return {{"title", settings.title},
                {"version", settings.version > 0 ? nlohmann::json(settings.version) : nlohmann::json(nullptr)},
                {"company", settings.company},
                {"icon", settings.icon}};
    }

    std::string SettingsBusyReason()
    {
        return g_isExporting.load() ? "An export is running, and it reads these: change them when it is over."
                                    : std::string();
    }
}

void EditorUIProjectScene::OpenProjectSettings()
{
    CloseProjectSettings();
    const ProjectService::GameSettings settings = Contexts::Get<ProjectService>()->ReadGameSettings();
    projectSettings.savedTitle = settings.title;
    projectSettings.title = settings.title;
    projectSettings.version = settings.version > 0 ? std::to_string(settings.version) : std::string();
    projectSettings.company = settings.company;
    projectSettings.icon = settings.icon;
    ReadSettingsIcon();

    ProjectService& projectService = *Contexts::Get<ProjectService>();
    const std::string directory = projectService.ActiveProjectDirectory();
    bool isBuiltByOwnCommand = false;
    {
        std::lock_guard<std::mutex> lock(projectService.projectMutex);
        isBuiltByOwnCommand = !projectService.activeProjectBuild.empty();
    }
    if (!isBuiltByOwnCommand && !directory.empty())
    {
        const ExportSettings development = ExportSettings::Read(std::filesystem::u8path(directory), true);
        const ExportSettings shipping = ExportSettings::Read(std::filesystem::u8path(directory), false);
        const bool isSameInBoth = development.Describe() == shipping.Describe();
        auto addRow = [this, isSameInBoth](const char* label, const char* otherLabel, bool isDevelopment,
                                           const ExportSettings& exported)
        {
            ProjectSettingsPopup::ExportRow row;
            row.label = label;
            row.isDevelopment = isDevelopment;
            row.isProblem = !exported.problem.empty();
            if (row.isProblem)
            {
                row.holds = exported.problem;
            }
            else if (isSameInBoth)
            {
                row.holds = std::string("The same game as ") + otherLabel + ".";
            }
            else
            {
                for (const std::string& held : exported.Describe())
                {
                    row.holds += (row.holds.empty() ? "" : " \xC2\xB7 ") + held;
                }
                if (row.holds.empty())
                {
                    row.holds = "Nothing of its own.";
                }
            }
            projectSettings.exports.push_back(row);
        };
        addRow("Dev", "Prod", true, development);
        addRow("Prod", "Dev", false, shipping);
    }
    projectSettings.isOpen = true;
    // Escape held from before the popup opened is not a request to close it.
    wasEscapeDown = true;
}

std::string EditorUIProjectScene::SettingsExportName(const ProjectSettingsPopup::ExportRow& row) const
{
    int version = 0;
    if (!ReadVersion(projectSettings.version, version))
    {
        version = 0;
    }
    return EditorUIExportScene::ExportFileName(projectSettings.title, version, EditorUIExportScene::HostPlatform(),
                                               row.isDevelopment);
}

bool EditorUIProjectScene::ChangeProjectSettings(const ProjectService::GameSettings& settings,
                                                 std::string& outReason)
{
    ProjectService* projectService = Contexts::Get<ProjectService>();
    const std::string title = projectService->ReadGameSettings().title;
    if (!projectService->ChangeGameSettings(settings, outReason))
    {
        return false;
    }
    if (projectService->ReadGameSettings().title != title)
    {
        Contexts::Get<TabService>()->TellProjectRenamed();
    }
    return true;
}

void EditorUIProjectScene::CloseProjectSettings()
{
    if (projectSettings.isOpen)
    {
        BendGUI::ClearInputFocus();
    }
    if (projectSettings.isChoosingIcon)
    {
        Contexts::Get<TabService>()->StopChoosingFolder();
    }
    DropSettingsPictures();
    projectSettings = ProjectSettingsPopup();
}

void EditorUIProjectScene::DropSettingsPictures()
{
    for (const ProjectSettingsPopup::IconPicture& picture : projectSettings.pictures)
    {
        GLuint texture = picture.texture;
        glDeleteTextures(1, &texture);
    }
    projectSettings.pictures.clear();
}

bool EditorUIProjectScene::ReadSettingsIcon()
{
    DropSettingsPictures();
    projectSettings.iconProblem.clear();
    if (projectSettings.icon.empty())
    {
        return true;
    }
    std::string directory;
    {
        ProjectService& projectService = *Contexts::Get<ProjectService>();
        std::lock_guard<std::mutex> lock(projectService.projectMutex);
        directory = projectService.activeProjectDirectory;
    }
    const std::filesystem::path given = std::filesystem::u8path(projectSettings.icon);
    const std::filesystem::path file = given.is_absolute() ? given : std::filesystem::path(directory) / given;
    std::vector<uint8_t> icon;
    bool isMade = false;
    if (!IconFile::ReadOrMake(file.u8string(), icon, isMade, projectSettings.iconProblem))
    {
        return false;
    }
    for (int size : kIconSizes)
    {
        IconFile::Picture picture;
        if (!IconFile::Draw(icon, size, picture))
        {
            continue;
        }
        GLuint texture = 0;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, picture.width, picture.height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                     picture.pixels.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glBindTexture(GL_TEXTURE_2D, 0);
        projectSettings.pictures.push_back({texture, picture.width, picture.height});
    }
    return true;
}

bool EditorUIProjectScene::SaveProjectSettings()
{
    projectSettings.problem = SettingsBusyReason();
    ProjectService::GameSettings settings;
    settings.title = projectSettings.title;
    settings.company = projectSettings.company;
    settings.icon = projectSettings.icon;
    if (projectSettings.problem.empty() && !ReadVersion(projectSettings.version, settings.version))
    {
        projectSettings.problem = "The version is a whole number from 1, or empty.";
    }
    if (projectSettings.problem.empty())
    {
        ChangeProjectSettings(settings, projectSettings.problem);
    }
    if (!projectSettings.problem.empty())
    {
        LogService::Log("[Action] Project Settings not saved: " + projectSettings.problem);
        return false;
    }
    LogService::Log("[Action] Project Settings saved: " +
                    SettingsJson(Contexts::Get<ProjectService>()->ReadGameSettings())
                        .dump(-1, ' ', false, nlohmann::json::error_handler_t::replace));
    CloseProjectSettings();
    return true;
}

void EditorUIProjectScene::DrawProjectSettings(int win_w, int win_h)
{
    // The icon chosen since the last frame, shown as it will be worn; one that
    // gives no icon says why and leaves the one before it.
    if (projectSettings.isChoosingIcon && !Contexts::Get<TabService>()->IsChoosingFolder())
    {
        projectSettings.isChoosingIcon = false;
        std::string chosen;
        if (Contexts::Get<TabService>()->TakeFolderChoice(chosen) == LocalDataService::FolderChoice::Chosen)
        {
            const std::string before = projectSettings.icon;
            projectSettings.icon = chosen;
            if (!ReadSettingsIcon())
            {
                const std::string problem = projectSettings.iconProblem;
                projectSettings.icon = before;
                ReadSettingsIcon();
                projectSettings.problem =
                    std::filesystem::u8path(chosen).filename().u8string() + " gives no icon: " + problem + ".";
            }
            else
            {
                projectSettings.problem.clear();
            }
        }
    }

    // GLFW's Escape, as the other popups read it.
    const int escapeKey = 256;
    const bool isEscapeDown = Input::Editor::IsKeyDown(escapeKey);
    const bool pressedEscape = isEscapeDown && !wasEscapeDown;
    wasEscapeDown = isEscapeDown;

    // The Export popup's frame. A row is a label, its field, and a note under
    // the field; the notes are measured first, since the popup is as tall as
    // they need.
    const float padding = 24.0f;
    const float popupWidth = Theme::PopupWidth;
    const float labelWidth = 92.0f;
    const float fieldWidth = popupWidth - padding * 2.0f - labelWidth;
    const float fieldHeight = Theme::HeightButton;
    const float noteScale = 0.38f;
    const float noteLineHeight = 18.0f;
    const float noteGap = 5.0f;
    const float rowGap = 14.0f;
    const float iconRowHeight = 64.0f;

    // A game that is out keeps its players' saves in a folder named for it
    // (Constants::UseGameDataFolder), so a new name is a new game to them.
    const bool isRenamed = projectSettings.title != projectSettings.savedTitle;
    struct TextRow
    {
        const char* label;
        std::string* value;
        const char* placeholder;
        std::string note;
        std::size_t mostCharacters;
        bool isWarning;
    };
    TextRow rows[] = {
        {"Name", &projectSettings.title, "The game's name",
         isRenamed ? "Players' saves are in a folder with the game's name: under a new one, a game already out "
                     "starts without them."
                   : "What Windows calls the game, and its .exe.",
         ProjectService::MaxTitleCharacters, isRenamed},
        {"Version", &projectSettings.version, "None", "A whole number, in the export's name and the .exe's details.",
         9, false},
        {"Company", &projectSettings.company, "None", "Whose game it is, in the .exe's details.",
         ProjectService::MaxCompanyCharacters, false}};

    std::vector<std::vector<std::string>> notes;
    float contentHeight = 0.0f;
    for (const TextRow& row : rows)
    {
        notes.push_back(BendGUI::WrapText(row.note, fieldWidth, noteScale));
        contentHeight += fieldHeight + noteGap + static_cast<float>(notes.back().size()) * noteLineHeight + rowGap;
    }
    const std::vector<std::string> iconNote = BendGUI::WrapText(kIconNote, fieldWidth, noteScale);
    contentHeight += iconRowHeight + noteGap + static_cast<float>(iconNote.size()) * noteLineHeight + rowGap;

    // The two exports: the folder's name on the label's line and what it
    // holds under it.
    const float exportNameHeight = 20.0f;
    std::vector<std::vector<std::string>> exportNotes;
    for (const ProjectSettingsPopup::ExportRow& row : projectSettings.exports)
    {
        exportNotes.push_back(BendGUI::WrapText(row.holds, fieldWidth, noteScale));
        contentHeight += exportNameHeight + static_cast<float>(exportNotes.back().size()) * noteLineHeight + rowGap;
    }

    const float buttonHeight = Theme::HeightButton;
    const float buttonScale = 0.45f;
    const float buttonPadding = 32.0f;
    const float saveWidth = BendGUI::GetTextWidth("Save", buttonScale) + buttonPadding;
    const float cancelWidth = BendGUI::GetTextWidth("Cancel", buttonScale) + buttonPadding;
    const float problemWidth = popupWidth - padding * 2.0f - saveWidth - cancelWidth - 24.0f;
    const std::vector<std::string> problemLines =
        projectSettings.problem.empty() ? std::vector<std::string>()
                                        : BendGUI::WrapText(projectSettings.problem, problemWidth, noteScale);
    const float footerHeight = std::max(buttonHeight, static_cast<float>(problemLines.size()) * noteLineHeight);

    const float separatorOffset = padding + 36.0f;
    const float popupHeight = separatorOffset + padding + contentHeight + 6.0f + footerHeight + padding;
    const float popupX = (static_cast<float>(win_w) - popupWidth) / 2.0f;
    const float popupY = std::max((static_cast<float>(win_h) - popupHeight) / 2.0f, 16.0f);

    // The dim takes the clicks behind the popup and closes nothing: a click
    // beside a popup being filled in would lose what was typed.
    const glm::vec4 dimColor = Theme::Dim;
    BendGUI::DrawButton(0.0f, 0.0f, static_cast<float>(win_w), static_cast<float>(win_h), dimColor, dimColor, 0.0f,
                        0.0f, glm::vec4(0.0f), nullptr, false);
    BendGUI::DrawPanel(popupX, popupY, popupWidth, popupHeight, Theme::Background, Theme::RadiusPanel,
                       Theme::StrokeRegular, Theme::Border);
    const float headingScale = 0.55f;
    BendGUI::DrawText("Project Settings", popupX + padding,
                      BendGUI::GetCenteredTextBaseline(popupY + padding + 12.0f, headingScale), headingScale,
                      Theme::TextLightGray);
    BendGUI::DrawSeparatorHorizontal(popupX, popupY + separatorOffset, popupWidth, Theme::StrokeRegular,
                                     Theme::Border);

    const float bodyScale = 0.42f;
    const float labelX = popupX + padding;
    const float fieldX = labelX + labelWidth;
    float y = popupY + separatorOffset + padding;
    projectSettings.areas.clear();
    auto drawNote = [&](const std::vector<std::string>& lines, const glm::vec4& color)
    {
        y += noteGap;
        for (const std::string& line : lines)
        {
            BendGUI::DrawText(line, fieldX, BendGUI::GetCenteredTextBaseline(y + noteLineHeight / 2.0f, noteScale),
                              noteScale, color);
            y += noteLineHeight;
        }
        y += rowGap;
    };

    bool isSubmitted = false;
    for (std::size_t rowIndex = 0; rowIndex < notes.size(); ++rowIndex)
    {
        TextRow& row = rows[rowIndex];
        BendGUI::DrawText(row.label, labelX, BendGUI::GetCenteredTextBaseline(y + fieldHeight / 2.0f, bodyScale),
                          bodyScale, Theme::TextLightGray);
        // One field at a time has a limit: the one being typed in.
        if (BendGUI::IsInputActive(*row.value))
        {
            BendGUI::LimitInputCharacters(*row.value, static_cast<int>(row.mostCharacters));
        }
        isSubmitted = BendGUI::DrawInput(fieldX, y, fieldWidth, fieldHeight, *row.value, Theme::Button,
                                         Theme::TextLightGray, Theme::RadiusButton, Theme::StrokeRegular,
                                         Theme::Border, row.placeholder, bodyScale) ||
                      isSubmitted;
        projectSettings.areas[row.label] = {fieldX, y, fieldWidth, fieldHeight};
        y += fieldHeight;
        drawNote(notes[rowIndex], row.isWarning ? glm::vec4(Theme::StatusWaiting) : glm::vec4(Theme::TextGray));
    }

    // The icon, at its three sizes on one foot, then what it is and its two
    // buttons.
    BendGUI::DrawText("Icon", labelX, BendGUI::GetCenteredTextBaseline(y + fieldHeight / 2.0f, bodyScale), bodyScale,
                      Theme::TextLightGray);
    float pictureX = fieldX;
    for (const ProjectSettingsPopup::IconPicture& picture : projectSettings.pictures)
    {
        const float width = static_cast<float>(picture.width);
        const float height = static_cast<float>(picture.height);
        BendGUI::DrawImage(picture.texture, pictureX, y + iconRowHeight - height, width, height);
        pictureX += width + 12.0f;
    }
    const float detailsX = projectSettings.pictures.empty() ? fieldX : pictureX + 8.0f;
    std::string iconName = projectSettings.icon.empty()
                               ? std::string("None: the engine's is worn.")
                               : std::filesystem::u8path(projectSettings.icon).filename().u8string();
    if (!projectSettings.iconProblem.empty())
    {
        iconName += ": " + projectSettings.iconProblem;
    }
    else if (!projectSettings.icon.empty() && projectSettings.pictures.empty())
    {
        iconName += " (it cannot be shown here)";
    }
    BendGUI::DrawText(CutToWidth(iconName, fieldX + fieldWidth - detailsX, bodyScale), detailsX,
                      BendGUI::GetCenteredTextBaseline(y + 12.0f, bodyScale), bodyScale,
                      projectSettings.iconProblem.empty() ? glm::vec4(Theme::TextLightGray)
                                                          : glm::vec4(Theme::StatusDown));
    const float smallHeight = Theme::HeightButtonSmall;
    const float smallY = y + iconRowHeight - smallHeight;
    const char* const chooseLabel = projectSettings.isChoosingIcon ? "Choosing..." : "Choose...";
    const float chooseWidth = BendGUI::GetTextWidth("Choosing...", bodyScale) + 24.0f;
    const bool clickedChoose =
        BendGUI::DrawButtonWithText(detailsX, smallY, chooseWidth, smallHeight, chooseLabel, Theme::Button,
                                    Theme::ButtonHover, Theme::TextLightGray, bodyScale, Theme::RadiusButtonSmall,
                                    Theme::StrokeRegular, Theme::Border);
    projectSettings.areas["Choose"] = {detailsX, smallY, chooseWidth, smallHeight};
    bool clickedRemove = false;
    if (!projectSettings.icon.empty())
    {
        const float removeX = detailsX + chooseWidth + 8.0f;
        const float removeWidth = BendGUI::GetTextWidth("Remove", bodyScale) + 24.0f;
        clickedRemove =
            BendGUI::DrawButtonWithText(removeX, smallY, removeWidth, smallHeight, "Remove", Theme::Button,
                                        Theme::ButtonHover, Theme::TextLightGray, bodyScale, Theme::RadiusButtonSmall,
                                        Theme::StrokeRegular, Theme::Border);
        projectSettings.areas["Remove"] = {removeX, smallY, removeWidth, smallHeight};
    }
    y += iconRowHeight;
    drawNote(iconNote, Theme::TextGray);

    // What the two exports are called and hold: read here, changed in the
    // manifest.
    for (std::size_t rowIndex = 0; rowIndex < exportNotes.size(); ++rowIndex)
    {
        const ProjectSettingsPopup::ExportRow& row = projectSettings.exports[rowIndex];
        const float nameBaseline = BendGUI::GetCenteredTextBaseline(y + exportNameHeight / 2.0f, bodyScale);
        BendGUI::DrawText(row.label, labelX, nameBaseline, bodyScale, Theme::TextLightGray);
        BendGUI::DrawText(CutToWidth(SettingsExportName(row), fieldWidth, bodyScale), fieldX, nameBaseline, bodyScale,
                          Theme::TextLightGray);
        y += exportNameHeight - noteGap;
        drawNote(exportNotes[rowIndex], row.isProblem ? glm::vec4(Theme::StatusDown) : glm::vec4(Theme::TextGray));
    }

    // Why it was not saved, left of the two ways out.
    y += 6.0f;
    float problemY = y + (footerHeight - static_cast<float>(problemLines.size()) * noteLineHeight) / 2.0f;
    for (const std::string& line : problemLines)
    {
        BendGUI::DrawText(line, labelX, BendGUI::GetCenteredTextBaseline(problemY + noteLineHeight / 2.0f, noteScale),
                          noteScale, Theme::StatusDown);
        problemY += noteLineHeight;
    }
    const float buttonY = y + footerHeight - buttonHeight;
    const float saveX = popupX + popupWidth - padding - saveWidth;
    const float cancelX = saveX - 8.0f - cancelWidth;
    const bool clickedCancel =
        BendGUI::DrawButtonWithText(cancelX, buttonY, cancelWidth, buttonHeight, "Cancel", Theme::Button,
                                    Theme::ButtonHover, Theme::TextLightGray, buttonScale, Theme::RadiusButton,
                                    Theme::StrokeRegular, Theme::Border);
    const bool clickedSave =
        BendGUI::DrawButtonWithText(saveX, buttonY, saveWidth, buttonHeight, "Save", Theme::Button,
                                    Theme::ButtonHover, Theme::TextLightGray, buttonScale, Theme::RadiusButton,
                                    Theme::StrokeRegular, Theme::Border);
    projectSettings.areas["Cancel"] = {cancelX, buttonY, cancelWidth, buttonHeight};
    projectSettings.areas["Save"] = {saveX, buttonY, saveWidth, buttonHeight};

    if (clickedChoose && !projectSettings.isChoosingIcon)
    {
        std::string reason;
        projectSettings.isChoosingIcon = Contexts::Get<TabService>()->BeginChoosingFolder(
            "Choose the game's icon", reason, LocalDataService::Choosing::IconFile);
        projectSettings.problem = projectSettings.isChoosingIcon ? std::string() : "No file was asked for: " + reason;
    }
    if (clickedRemove)
    {
        projectSettings.icon.clear();
        projectSettings.problem.clear();
        ReadSettingsIcon();
    }
    if (clickedSave || isSubmitted)
    {
        SaveProjectSettings();
    }
    else if (clickedCancel || pressedEscape)
    {
        LogService::Log("[Action] Project Settings closed without saving.");
        CloseProjectSettings();
    }
}

nlohmann::json EditorUIProjectScene::ProjectSettingsState() const
{
    nlohmann::json areas = nlohmann::json::object();
    for (const auto& area : projectSettings.areas)
    {
        areas[area.first] = area.second;
    }
    nlohmann::json pictures = nlohmann::json::array();
    for (const ProjectSettingsPopup::IconPicture& picture : projectSettings.pictures)
    {
        pictures.push_back(picture.width);
    }
    nlohmann::json exports = nlohmann::json::object();
    for (const ProjectSettingsPopup::ExportRow& row : projectSettings.exports)
    {
        exports[row.isDevelopment ? "dev" : "prod"] = {
            {"name", SettingsExportName(row)}, {"holds", row.holds}, {"problem", row.isProblem}};
    }
    return {{"title", projectSettings.title},
            {"exports", exports},
            {"version", projectSettings.version},
            {"company", projectSettings.company},
            {"icon", projectSettings.icon},
            {"iconShownAt", pictures},
            {"choosingIcon", projectSettings.isChoosingIcon},
            {"problem", projectSettings.problem.empty() ? projectSettings.iconProblem : projectSettings.problem},
            {"areas", areas}};
}

void EditorUIProjectScene::RegisterProjectSettingsCommands(const AddCommand& add)
{
    auto availability = [this]()
    {
        const std::string unavailable = ProjectUnavailability();
        return unavailable.empty() ? SettingsBusyReason() : unavailable;
    };

    CommandSpec show;
    show.name = "show_project_settings";
    show.description = "Open the Project Settings popup, as the gear beside the project's name on its map and the "
                       "Export popup's Project Settings button do: the game's name, version, company and icon, "
                       "which an export gives the game's executable, and, to read, what its dev and prod exports "
                       "are called and hold (project.json's \"exports\"). Save writes them into project.json; Cancel or "
                       "Escape closes it and changes nothing. Answers the settings as they are; get_state's "
                       "editor.popup is \"project-settings\" while it is up, and editor.projectSettings what it "
                       "holds, with where its fields and buttons are.";
    show.category = "project";
    show.inputSchema = {{"type", "object"}, {"properties", nlohmann::json::object()}};
    add(
        show,
        [this](const nlohmann::json&, CommandReply reply)
        {
            isExportPopupOpen = false;
            OpenProjectSettings();
            reply.Succeed("The Project Settings popup is open.",
                          SettingsJson(Contexts::Get<ProjectService>()->ReadGameSettings()));
        },
        availability);

    CommandSpec set;
    set.name = "set_project_settings";
    set.description = "Change the game's name, version, company or icon, as the Project Settings popup's Save does, "
                      "and write project.json; what is not named stays as it is. An export gives them to the game's "
                      "executable: the name is what Windows calls it, the icon what Explorer and the taskbar show. "
                      "A game already out keeps its players' saves in a folder with its name, so under a new one it "
                      "starts without them. Answers the settings as they are now.";
    set.category = "project";
    set.inputSchema = {
        {"type", "object"},
        {"minProperties", 1},
        {"properties",
         {{"title", {{"type", "string"}, {"description", "The game's name, up to 24 characters."}}},
          {"version",
           {{"type", "integer"},
            {"minimum", 0},
            {"maximum", (std::numeric_limits<int>::max)()},
            {"description", "The project's own number, from 1; 0 takes it away."}}},
          {"company",
           {{"type", "string"},
            {"description", "Whose game it is, up to 64 characters; an empty string takes it away."}}},
          {"icon",
           {{"type", "string"},
            {"description", "A file's path, whole or in the project: a .ico in the project is named where it is; one "
                            "from elsewhere, or a PNG or JPEG made into one, is written as assets/icon.ico. An empty "
                            "string takes the icon away, and the game wears the engine's."}}}}}};
    add(
        set,
        [this](const nlohmann::json& args, CommandReply reply)
        {
            // What is typed in the popup is the user's, and it would be saved
            // over this or lost.
            if (projectSettings.isOpen)
            {
                reply.Fail("The Project Settings popup is open: save or cancel it first.");
                return;
            }
            ProjectService* projectService = Contexts::Get<ProjectService>();
            ProjectService::GameSettings settings = projectService->ReadGameSettings();
            if (args.empty())
            {
                reply.Fail("Nothing was named to change: title, version, company or icon.", SettingsJson(settings));
                return;
            }
            settings.title = args.value("title", settings.title);
            settings.version = args.value("version", settings.version);
            settings.company = args.value("company", settings.company);
            settings.icon = args.value("icon", settings.icon);
            std::string reason;
            if (!ChangeProjectSettings(settings, reason))
            {
                reply.Fail(reason);
                return;
            }
            reply.Succeed("The project's settings are written.", SettingsJson(projectService->ReadGameSettings()));
        },
        availability);
}
