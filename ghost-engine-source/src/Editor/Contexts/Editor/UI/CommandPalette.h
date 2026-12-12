#pragma once

#include <functional>
#include <string>
#include <vector>

// The command palette (Cmd+K, Ctrl+K on Windows; editor-commands.md M5): a
// popup over the dimmed window, a filter field, and every command that needs
// no argument it is not given — one entry per choice of a command whose one
// argument is a choice ("Set view: game") — with its keys, and the ones that
// cannot run now greyed with why. Up and Down choose, Enter or a click runs,
// Escape, a click outside or Cmd+K again closes. Commands that only read are
// left out: they show nothing.
//
// The editor's, not a screen's: EditorUI owns the one palette, and Home and
// the editor each draw it over themselves while it is open, in its layer,
// so it is the same list, with the same state, wherever it is opened from.
// What it lists and runs is the CommandRegistry's; on Home most of it is
// greyed with "No project is open."
class CommandPalette
{
public:
    void Open();
    void Close();
    bool IsOpen() const { return isOpen; }

    // Drawn last, over everything the screen drew, in a layer of its own that
    // covers the whole window, so nothing behind it is hovered or clicked
    // (BendGUI::BeginLayer). Runs the chosen command and closes.
    void Draw(int win_w, int win_h);

    // The keys that run a command with these arguments (JSON text), for each
    // row to show; the key bindings are whoever registered them.
    void SetShortcutLookup(std::function<std::string(const std::string&, const std::string&)> lookup)
    {
        shortcutLookup = std::move(lookup);
    }

private:
    struct Entry
    {
        std::string title;
        std::string command;
        std::string argumentsJson;
        std::string shortcut;
        std::string unavailableReason;
    };
    // Every entry, filtered by what was typed and in the order shown.
    std::vector<Entry> Entries() const;

    // The popup itself, inside Draw's layer.
    void DrawPopup(int win_w, int win_h);

    std::function<std::string(const std::string&, const std::string&)> shortcutLookup;

    bool isOpen = false;
    // Set when it opens, so the filter takes the keys on the frame it is drawn.
    bool shouldFocus = false;
    // A member rather than a local: BendGUI knows a field by its buffer's address.
    std::string filter;
    std::string lastFilter;
    size_t highlight = 0;
    bool wasEscapeDown = false;
    bool wasUpDown = false;
    bool wasDownDown = false;
    bool wasToggleDown = false;
    // Where the pointer was last frame: a row it rests on is highlighted only
    // when it moves there, so Up and Down are not undone by a pointer at rest.
    double lastPointerX = 0.0;
    double lastPointerY = 0.0;
};
