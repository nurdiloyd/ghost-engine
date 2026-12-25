// The command palette (editor-commands.md M5): the person's view of the same
// commands the keys and the agents run, from one list filtered by typing. The
// editor's, on Home as in a project.

#include "Contexts/Editor/UI/CommandPalette.h"

#include "BendGUI.h"
#include "Contexts/Contexts.h"
#include "Contexts/Editor/UI/Theme.h"
#include "Contexts/Editor/UI/UIService.h"
#include "Contexts/Services/CommandRegistry.h"
#include "Infrastructure/Input.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <sstream>

namespace
{
    // GLFW key codes, named here as the shortcuts name theirs.
    const int EscapeKey = 256;
    const int DownKey = 264;
    const int UpKey = 265;
    const int KKey = 75;

    // At most this many rows at once; the list follows the highlight past them.
    const size_t MaximumVisibleRows = 9;

    std::string Lowercase(std::string text)
    {
        std::transform(text.begin(), text.end(), text.begin(),
                       [](unsigned char character) { return static_cast<char>(std::tolower(character)); });
        return text;
    }

    // "focus_selection" as a person reads it: "Focus selection".
    std::string Humanize(const std::string& name)
    {
        std::string title = name;
        std::replace(title.begin(), title.end(), '_', ' ');
        if (!title.empty())
        {
            title[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(title[0])));
        }
        return title;
    }

    // Text cut to fit a width, with an ellipsis when it had to be.
    std::string FitText(std::string text, float width, float scale)
    {
        if (BendGUI::GetTextWidth(text, scale) <= width)
        {
            return text;
        }
        while (!text.empty() && BendGUI::GetTextWidth(text + "...", scale) > width)
        {
            text.pop_back();
        }
        return text + "...";
    }
}

void CommandPalette::Open()
{
    UIService* uiService = Contexts::Get<UIService>();
    isOpen = true;
    shouldFocus = true;
    filter.clear();
    lastFilter.clear();
    highlight = 0;
    // The key that opened it is still down: it must not count as the press
    // that closes it.
    wasToggleDown = true;
    wasUpDown = false;
    wasDownDown = false;
    lastPointerX = uiService->currentMouseX;
    lastPointerY = uiService->currentMouseY;
}

void CommandPalette::Close()
{
    isOpen = false;
    // A field no longer drawn keeps the keys otherwise, and every shortcut
    // would go on thinking they are being typed.
    if (BendGUI::IsInputActive(filter))
    {
        BendGUI::ClearInputFocus();
    }
}

std::vector<CommandPalette::Entry> CommandPalette::Entries() const
{
    CommandRegistry* registry = Contexts::Get<CommandRegistry>();
    nlohmann::json commands = registry->Describe();

    // The keys that run a command with exactly these arguments, as whoever
    // binds the keys says.
    auto shortcutFor = [this](const std::string& command, const nlohmann::json& arguments)
    {
        return shortcutLookup ? shortcutLookup(command, arguments.dump()) : std::string();
    };

    std::vector<Entry> entries;
    for (const nlohmann::json& command : commands)
    {
        std::string name = command["name"].get<std::string>();
        if (command["readsOnly"].get<bool>() || name == "show_command_palette")
        {
            continue;
        }

        const nlohmann::json& schema = command["inputSchema"];
        nlohmann::json required = schema.value("required", nlohmann::json::array());
        std::string unavailableReason = command["unavailableReason"].get<std::string>();

        // One that asks for some argument without saying which: run with none
        // it would do nothing.
        if (required.empty() && schema.value("minProperties", 0) > 0)
        {
            continue;
        }
        if (required.empty())
        {
            nlohmann::json arguments = nlohmann::json::object();
            entries.push_back({Humanize(name), name, arguments.dump(), shortcutFor(name, arguments),
                               unavailableReason});
            continue;
        }

        // One argument that is a choice: an entry for each choice.
        if (required.size() == 1)
        {
            std::string argumentName = required[0].get<std::string>();
            const nlohmann::json& property = schema["properties"][argumentName];
            if (property.contains("enum"))
            {
                for (const nlohmann::json& choice : property["enum"])
                {
                    nlohmann::json arguments = {{argumentName, choice}};
                    std::string choiceText = choice.is_string() ? choice.get<std::string>() : choice.dump();
                    entries.push_back({Humanize(name) + ": " + choiceText, name, arguments.dump(),
                                       shortcutFor(name, arguments), unavailableReason});
                }
            }
        }
    }

    // Every word typed must be in the title or the name; titles that begin
    // with what was typed come first, then what can run, then by title.
    std::string query = Lowercase(filter);
    std::vector<std::string> words;
    std::istringstream splitter(query);
    for (std::string word; splitter >> word;)
    {
        words.push_back(word);
    }

    std::vector<Entry> matching;
    for (const Entry& entry : entries)
    {
        std::string haystack = Lowercase(entry.title) + " " + entry.command;
        bool matches = std::all_of(words.begin(), words.end(),
                                   [&haystack](const std::string& word) { return haystack.find(word) != std::string::npos; });
        if (matches)
        {
            matching.push_back(entry);
        }
    }

    std::string trimmedQuery = words.empty() ? "" : query.substr(query.find_first_not_of(' '));
    std::stable_sort(matching.begin(), matching.end(), [&trimmedQuery](const Entry& first, const Entry& second)
    {
        bool firstLeads = !trimmedQuery.empty() && Lowercase(first.title).rfind(trimmedQuery, 0) == 0;
        bool secondLeads = !trimmedQuery.empty() && Lowercase(second.title).rfind(trimmedQuery, 0) == 0;
        if (firstLeads != secondLeads)
        {
            return firstLeads;
        }
        bool firstRuns = first.unavailableReason.empty();
        bool secondRuns = second.unavailableReason.empty();
        if (firstRuns != secondRuns)
        {
            return firstRuns;
        }
        return first.title < second.title;
    });
    return matching;
}

void CommandPalette::Draw(int win_w, int win_h)
{
    BendGUI::BeginLayer("editor.command-palette");
    BendGUI::OccupyRect(0.0f, 0.0f, (float)win_w, (float)win_h);
    DrawPopup(win_w, win_h);
    BendGUI::EndLayer();
}

void CommandPalette::DrawPopup(int win_w, int win_h)
{
    UIService* uiService = Contexts::Get<UIService>();

    bool isEscapeDown = Input::Editor::IsKeyDown(EscapeKey);
    bool pressedEscape = isEscapeDown && !wasEscapeDown;
    wasEscapeDown = isEscapeDown;

    bool isToggleDown = Input::Editor::IsCommandKeyDown() && Input::Editor::IsKeyDown(KKey);
    bool pressedToggle = isToggleDown && !wasToggleDown;
    wasToggleDown = isToggleDown;

    bool isUpDown = Input::Editor::IsKeyDown(UpKey);
    bool isDownDown = Input::Editor::IsKeyDown(DownKey);
    bool pressedUp = isUpDown && !wasUpDown;
    bool pressedDown = isDownDown && !wasDownDown;
    wasUpDown = isUpDown;
    wasDownDown = isDownDown;

    if (pressedEscape || pressedToggle)
    {
        Close();
        return;
    }

    std::vector<Entry> entries = Entries();
    if (filter != lastFilter)
    {
        highlight = 0;
        lastFilter = filter;
    }
    if (!entries.empty())
    {
        if (pressedDown)
        {
            highlight = (highlight + 1) % entries.size();
        }
        if (pressedUp)
        {
            highlight = (highlight + entries.size() - 1) % entries.size();
        }
        highlight = std::min(highlight, entries.size() - 1);
    }

    float popupWidth = Theme::PopupWidth;
    float padding = Theme::CardPadding(8.0f);
    float inputHeight = Theme::HeightButtonSmall;
    float rowHeight = Theme::HeightButtonSmall;
    // The keys' line under the list is a row of its own, and the popup ends
    // `padding` under it, as far as the field starts from its top.
    float footerHeight = rowHeight;
    size_t visibleRows = std::max<size_t>(1, std::min(entries.size(), MaximumVisibleRows));
    float listHeight = rowHeight * (float)visibleRows;
    float popupHeight = padding + inputHeight + Theme::PanelGap + listHeight + footerHeight + padding;
    float popupX = ((float)win_w - popupWidth) / 2.0f;
    float popupY = std::max(16.0f, (float)win_h * 0.16f);

    // The dim, as the settings popup has it: a click outside closes.
    glm::vec4 dimColor = Theme::Dim;
    bool clickedDim = BendGUI::DrawButton(0.0f, 0.0f, (float)win_w, (float)win_h, dimColor, dimColor, 0.0f, 0.0f,
                                          glm::vec4(0.0f), nullptr, false);
    bool isPointerInPopup = (uiService->currentMouseX >= popupX && uiService->currentMouseX <= popupX + popupWidth &&
                             uiService->currentMouseY >= popupY && uiService->currentMouseY <= popupY + popupHeight);
    if (clickedDim && !isPointerInPopup)
    {
        Close();
        return;
    }

    BendGUI::DrawPanel(popupX, popupY, popupWidth, popupHeight, Theme::Background, Theme::RadiusPanel, Theme::StrokeRegular,
                       Theme::Border);

    float textScale = 0.44f;
    float inputX = popupX + padding;
    float inputY = popupY + padding;
    float inputWidth = popupWidth - padding * 2.0f;
    bool submitted = BendGUI::DrawInput(inputX, inputY, inputWidth, inputHeight, filter, Theme::Button,
                                        Theme::TextLightGray, Theme::RadiusButtonSmall, Theme::StrokeRegular, Theme::Border,
                                        "Type a command...", textScale);
    if (shouldFocus)
    {
        BendGUI::FocusInput(filter);
        shouldFocus = false;
    }

    // The window of rows the highlight is in.
    size_t firstRow = 0;
    if (highlight >= MaximumVisibleRows)
    {
        firstRow = highlight - MaximumVisibleRows + 1;
    }

    bool pointerMoved = (uiService->currentMouseX != lastPointerX || uiService->currentMouseY != lastPointerY);
    lastPointerX = uiService->currentMouseX;
    lastPointerY = uiService->currentMouseY;

    float listY = inputY + inputHeight + Theme::PanelGap;
    float rowX = popupX + Theme::CardPadding(8.0f);
    float rowWidth = popupWidth - (Theme::CardPadding(8.0f) * 2.0f);
    bool clickedRow = false;
    if (entries.empty())
    {
        BendGUI::DrawText("No command matches.", popupX + padding + Theme::TextInset,
                          BendGUI::GetCenteredTextBaseline(listY + rowHeight * 0.5f, textScale), textScale,
                          Theme::TextGray);
    }
    for (size_t row = 0; row < visibleRows && firstRow + row < entries.size(); ++row)
    {
        size_t index = firstRow + row;
        const Entry& entry = entries[index];
        float rowY = listY + rowHeight * (float)row;
        bool canRun = entry.unavailableReason.empty();

        bool isHovered = false;
        bool clicked = BendGUI::DrawButton(rowX, rowY, rowWidth, rowHeight, glm::vec4(0.0f), glm::vec4(0.0f),
                                           Theme::RadiusButtonSmall, 0.0f, glm::vec4(0.0f), &isHovered, canRun);
        if (isHovered && pointerMoved)
        {
            highlight = index;
        }
        if (index == highlight)
        {
            BendGUI::DrawPanel(rowX, rowY, rowWidth, rowHeight, Theme::Button, Theme::RadiusButtonSmall);
        }

        // The keys, or why it cannot run, on the right; the title takes the rest.
        float baseline = BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, textScale);
        std::string trailing = canRun ? entry.shortcut : entry.unavailableReason;
        float trailingScale = canRun ? textScale : 0.38f;
        float trailingRoom = rowWidth * 0.45f;
        trailing = FitText(trailing, trailingRoom, trailingScale);
        float trailingWidth = BendGUI::GetTextWidth(trailing, trailingScale);
        BendGUI::DrawText(trailing, rowX + rowWidth - Theme::TextInset - trailingWidth,
                          BendGUI::GetCenteredTextBaseline(rowY + rowHeight * 0.5f, trailingScale), trailingScale,
                          Theme::TextGray);
        std::string title = FitText(entry.title, rowWidth - trailingWidth - 40.0f, textScale);
        BendGUI::DrawText(title, rowX + Theme::TextInset, baseline, textScale, canRun ? Theme::TextLightGray : Theme::TextGray);

        if (clicked)
        {
            highlight = index;
            clickedRow = true;
        }
    }

    BendGUI::DrawText("Up and Down to choose, Enter to run, Esc to close", popupX + padding + Theme::TextInset,
                      BendGUI::GetCenteredTextBaseline(popupY + popupHeight - padding - footerHeight * 0.5f, 0.36f),
                      0.36f, Theme::TextGray);

    // Enter drops the field's focus as it submits; a palette still open takes
    // it back, so typing goes on where it was.
    if (!submitted && !clickedRow)
    {
        return;
    }
    if (entries.empty() || !entries[highlight].unavailableReason.empty())
    {
        BendGUI::FocusInput(filter);
        return;
    }

    Entry chosen = entries[highlight];
    Close();
    Contexts::Get<CommandRegistry>()->Execute(chosen.command, nlohmann::json::parse(chosen.argumentsJson),
                                              "palette");
}
