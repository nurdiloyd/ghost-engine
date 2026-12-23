#pragma once
#include "Infrastructure/ServiceLocator.h"
#include "Contexts/IAppContextUnit.h"
#include "Infrastructure/Bridges/IGLBridge.h"
#include "Infrastructure/DisplaySettings.h"
#include <memory>
#include <string>

class WindowService : public IAppContextUnit
{
public:
    void Bind() override;
    void Update() override;
    void Shutdown() override;

    IGLBridge* GetBridge() const;
    bool HasWindow() const { return m_bridge != nullptr; }

    void* GetNativeWindow() const { return m_bridge ? m_bridge->GetNativeWindow() : nullptr; }
    void GetFramebufferSize(int* width, int* height) const { if (m_bridge) m_bridge->GetFramebufferSize(width, height); }

    // The display settings (sands-engine.md E10). A player gives its window
    // to its game: before CreateContexts it asks for the window to start
    // hidden, then hands over the game's title and where its settings are
    // kept, and the window is shown as they say. The editor does neither, and
    // its window stays its own.
    static void OpenHidden();
    void UseWindowForGame(const std::string& title, const std::string& settingsPath);
    bool IsWindowTheGame() const { return isWindowTheGame; }

    // What a settings menu reads and sets. Apply checks them (false, with
    // why, and nothing changed, for a mode or a size or a scale out of range),
    // keeps them, and in a player shows the window as they say and, with
    // `isKept`, writes them to the game's settings file. In the editor they
    // are kept and change nothing.
    const DisplaySettings& Display() const { return settings; }
    bool ApplyDisplay(const DisplaySettings& newSettings, bool isKept, std::string& outError);
    // The display the window is on.
    DisplayInfo CurrentDisplay() const;

    // How many of the window's pixels a target `pixelWidth` by `pixelHeight`
    // is drawn at, across and down: the setting, or for "auto" what keeps the
    // target to DisplaySettings::AutoRenderPixels; 1 in the editor.
    float RenderScaleFor(int pixelWidth, int pixelHeight) const;
    // Where the settings are kept, empty in the editor.
    const std::string& SettingsPath() const { return settingsPath; }

    // A game's Quit: in a player the main loop ends as the window's close
    // button ends it, the game saved on the way out (GameHost::Clear). False,
    // and nothing done, in the editor, whose window is its own.
    bool RequestQuit();

    // The window shown or hidden, and its frame in window points (its
    // top-left corner on the desktop, its size): editor-tabs.md M0's levers,
    // for a window that hands its place to another. Hidden is never
    // minimized, since a minimized window draws nothing.
    void SetWindowVisible(bool isVisible);
    bool IsWindowVisible() const;
    bool IsWindowForeground() const;
    void SetWindowFrame(int x, int y, int width, int height);
    void ReadWindowFrame(int* x, int* y, int* width, int* height) const;

    // A main loop with nothing to do sleeps in WaitForEvents, up to `seconds`
    // (editor-tabs.md D8: a tab behind the window, idle); WakeMainLoop,
    // from any thread, ends that wait at once, as a request to the agent
    // server does. Nothing before the window exists or after it is gone.
    void WaitForEvents(double seconds);
    static void WakeMainLoop();

    // THE LOOP'S PACE (editor-performance.md M4 (2)). An editor draws a frame
    // the moment something changes, and while nothing does it waits between
    // frames, so an untouched window costs nearly nothing. The user's hand is
    // one such change: every event of the window's own (the pointer, a
    // button, a key, a character, the wheel, focus, size, minimising) and of
    // a remote one (TabFrame's link) is noted here, and the frames after it
    // come at full pace for a while, for what it set moving to settle.
    // Something drawn that moves with no hand behind it (a transition, the
    // dashes of a running edge) asks for the next frame with KeepDrawing.
    // Any thread for the first two, the main thread for the last two. Each
    // touch is counted by where it came from (get_state's window.touches),
    // so a window that keeps waking can be asked why.
    enum class Touch
    {
        Pointer,
        Button,
        PointerEnter,
        Key,
        Character,
        Wheel,
        Focus,
        Minimise,
        Size,
        LinkEvent,
        LinkWindow,
        LinkPointer,
        Count
    };
    static void NoteUserInput(Touch touch);
    static double SecondsSinceUserInput();
    // The same for a touch that can change something: any but the pointer's
    // own moves (Pointer, PointerEnter, and LinkPointer in a tab), which
    // light a button and turn no world.
    static double SecondsSinceUserActed();
    static long long TouchCount(Touch touch);
    static const char* TouchName(Touch touch);
    static void KeepDrawing();
    static bool TakeKeepDrawing();
    // Whether this frame is one KeepDrawing asked for (what TakeKeepDrawing
    // last answered).
    static bool IsKeepDrawingFrame();
    // Whether the window the user sees is minimised: this process's own, or
    // the shell's for a tab.
    bool IsWindowMinimized() const;
    // The system's handle of this process's own window (an HWND on Windows,
    // null elsewhere), which another process may wake: a tab's shell, a
    // shell's tabs (TabLink).
    void* GetSystemWindowHandle() const;

    // The window the user sees is another process's from here on
    // (IRemoteWindow, editor-tabs-shell.md): an editor that is a tab of a
    // shell's window. Null puts this process's own window back.
    void UseRemoteWindow(class IRemoteWindow* remoteWindow);

    // This process's own window is never to be seen: it is a tab, whose
    // picture the shell shows in a window of its own, and its own window,
    // which nothing draws into, would stand on the desktop as a black one.
    // From here on SetWindowVisible(true) and SetWindowFrame do nothing, and
    // the commands that would call them refuse with WhyWindowIsKeptHidden.
    void KeepOwnWindowHidden(const std::string& why);
    bool IsOwnWindowKeptHidden() const { return !whyWindowIsKeptHidden.empty(); }
    const std::string& WhyWindowIsKeptHidden() const { return whyWindowIsKeptHidden; }

private:
    void ApplyToWindow();
    bool Save(std::string& outError) const;

    std::unique_ptr<IGLBridge> m_bridge;
    DisplaySettings settings;
    bool isWindowTheGame = false;
    // Whether the settings in force are the ones in the file: set_window_size
    // makes a session's window without writing it, and a window the player
    // resized is written on the way out only when they are.
    bool isSessionOnly = false;
    std::string settingsPath;
    std::string whyWindowIsKeptHidden;
};
