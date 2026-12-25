#include "Infrastructure/Input.h"

#include <algorithm>
#include <array>
#include <atomic>

// Play/Stop toggle, defined in EditorUIProjectScene.cpp (the same flag SceneService
// consumes). Declared extern here — rather than including an editor/game header —
// so game-input gating stays decoupled from those modules. Only ever touched on
// the main thread, but its definition is std::atomic<bool>, so match that type.
#include "Contexts/Game/PlayMode.h"

namespace
{
    // Held state: true between a key's press and its matching release.
    std::array<bool, Input::MaxKeyCode> s_keyDown = {};

    // Edges latched as events arrive, then promoted at the start of a frame
    // into the frame's set, which a game reads from its Update (WasPressed),
    // and kept for a behaviour step's set (WasPressedInStep). Splitting
    // "latched" from "active" lets edges survive frames that run zero fixed
    // substeps — roughly half of all render frames on a 120 Hz display —
    // instead of being cleared before any behaviour sees them.
    std::array<bool, Input::MaxKeyCode> s_pressedLatched = {};
    std::array<bool, Input::MaxKeyCode> s_releasedLatched = {};
    std::array<bool, Input::MaxKeyCode> s_pressedActive = {};
    std::array<bool, Input::MaxKeyCode> s_releasedActive = {};

    // Edges waiting for the first substep of a game that steps in substeps —
    // the AI scene, whose behaviours read the keyboard there.
    // BeginGameFrame runs every frame for every game and takes the latches, so
    // it hands the substep loop its share here, where a frame that runs no
    // substep cannot lose it: before this, the substep loop promoted latches
    // BeginGameFrame had already emptied, and no Pressed or Released reached a
    // substep at all (found in native-behaviours.md M2).
    std::array<bool, Input::MaxKeyCode> s_pressedForStep = {};
    std::array<bool, Input::MaxKeyCode> s_releasedForStep = {};
    // The edges of the substep running now: the kept ones on a frame's first
    // substep, none on its later ones. Apart from the frame's set, so that a
    // game which reads keys in its Update after stepping its world (Sands)
    // still sees this frame's taps once however many substeps it ran: before
    // these, a frame of two substeps cleared the set the game then read, and
    // a frame of none left a tap to be seen again on the next.
    std::array<bool, Input::MaxKeyCode> s_pressedInStep = {};
    std::array<bool, Input::MaxKeyCode> s_releasedInStep = {};

    bool s_textInputFocused = false;

    // True until something says otherwise, so a host that never publishes it —
    // a test, a tool — is not silently deaf.
    bool s_gameViewActive = true;
    bool s_isWindowFocused = true;
    float s_rumbleLow = 0.0f;
    float s_rumbleHigh = 0.0f;
    float s_lastRumbleLow = 0.0f;
    float s_lastRumbleHigh = 0.0f;

    // Pointer state, republished whole every frame by the editor. Unlike the
    // keyboard there is nothing to latch across frames: the publish is once per
    // frame and the consumers read once per frame, so the edges computed at
    // publish time are exactly the edges of that frame.
    constexpr int kMouseButtonCount = static_cast<int>(MouseButton::Count);
    double s_mouseX = 0.0;
    double s_mouseY = 0.0;
    double s_scrollDelta = 0.0;
    std::array<bool, kMouseButtonCount> s_mouseDown = {};
    std::array<bool, kMouseButtonCount> s_mousePressed = {};
    std::array<bool, kMouseButtonCount> s_mouseReleased = {};

    // The mouse's edges for a substep loop, kept and handed over as the
    // keyboard's are (s_pressedForStep): waiting for the first substep, then
    // active for it alone.
    std::array<bool, kMouseButtonCount> s_mousePressedForStep = {};
    std::array<bool, kMouseButtonCount> s_mouseReleasedForStep = {};
    std::array<bool, kMouseButtonCount> s_mousePressedInStep = {};
    std::array<bool, kMouseButtonCount> s_mouseReleasedInStep = {};

    // Where the pointer is reported while game input is refused: off the
    // window, which every panel's hit test already treats as nowhere. Panels
    // start at 0, so -1 is outside all of them without any of them knowing.
    constexpr double kParkedPointer = -1.0;

    // Mouse look: asked for in the game phase and taken by the host at the
    // start of the next frame (s_pointerCaptureRequested), the request that
    // decision was made on, and what the host decided.
    bool s_pointerCaptureRequested = false;
    bool s_lastPointerCaptureRequest = false;
    bool s_pointerCaptured = false;
    double s_lookDeltaX = 0.0;
    double s_lookDeltaY = 0.0;

    // The gamepad, republished whole every frame as the pointer is, with its
    // buttons' edges computed at the publish.
    constexpr int kGamepadButtonCount = static_cast<int>(GamepadButton::Count);
    constexpr int kGamepadAxisCount = static_cast<int>(GamepadAxis::Count);
    GamepadState s_gamepad;
    std::array<bool, kGamepadButtonCount> s_gamepadPressed = {};
    std::array<bool, kGamepadButtonCount> s_gamepadReleased = {};

    bool IsGamepadButtonInRange(GamepadButton button)
    {
        int index = static_cast<int>(button);
        return index >= 0 && index < kGamepadButtonCount;
    }

    bool IsKeyInRange(int keyCode)
    {
        return keyCode >= 0 && keyCode < Input::MaxKeyCode;
    }

    bool IsMouseButtonInRange(MouseButton button)
    {
        int index = static_cast<int>(button);
        return index >= 0 && index < kMouseButtonCount;
    }

    void PromoteLatchedKeyEdges()
    {
        for (int keyCode = 0; keyCode < Input::MaxKeyCode; ++keyCode)
        {
            s_pressedActive[keyCode] = s_pressedLatched[keyCode];
            s_releasedActive[keyCode] = s_releasedLatched[keyCode];
            s_pressedLatched[keyCode] = false;
            s_releasedLatched[keyCode] = false;
        }
    }
}

void Input::RecordKey(int keyCode, int action)
{
    if (!IsKeyInRange(keyCode))
    {
        return;
    }

    // action == 2 is OS key-repeat: ignore it so a merely-held key does not
    // re-latch a pressed edge every repeat tick.
    if (action == 1)
    {
        // Latch a pressed edge only on the actual down transition. This also
        // guards against a producer that resends action==1 to simulate a hold
        // (the agent server), which would otherwise double-fire pressed().
        if (!s_keyDown[keyCode])
        {
            s_pressedLatched[keyCode] = true;
        }
        s_keyDown[keyCode] = true;
    }
    else if (action == 0)
    {
        s_keyDown[keyCode] = false;
        s_releasedLatched[keyCode] = true;
    }
}

void Input::PublishTextInputFocus(bool focused)
{
    s_textInputFocused = focused;
}

void Input::PublishGameViewActive(bool active)
{
    s_gameViewActive = active;
}

void Input::PublishMouseState(double positionX, double positionY,
                              bool leftDown, bool middleDown, bool rightDown,
                              double scrollDelta)
{
    s_mouseX = positionX;
    s_mouseY = positionY;
    s_scrollDelta = scrollDelta;

    const bool nowDown[kMouseButtonCount] = {leftDown, middleDown, rightDown};
    for (int index = 0; index < kMouseButtonCount; ++index)
    {
        s_mousePressed[index] = nowDown[index] && !s_mouseDown[index];
        s_mouseReleased[index] = !nowDown[index] && s_mouseDown[index];
        s_mouseDown[index] = nowDown[index];
    }
}

void Input::BeginGameFrame()
{
    // A hosted game updates once per frame, so every latched edge is promoted at
    // once — there is no substep loop to spread them over, which is the whole
    // difference from BeginBehaviourStep. The same edges are kept for a substep
    // loop, if the game has one, until its first substep takes them; taps made
    // while nothing is being played are nobody's, and are not kept for the first
    // step of the next run.
    bool isPlaying = g_isPlaying.load();
    for (int keyCode = 0; keyCode < Input::MaxKeyCode; ++keyCode)
    {
        s_pressedForStep[keyCode] = isPlaying && (s_pressedForStep[keyCode] || s_pressedLatched[keyCode]);
        s_releasedForStep[keyCode] = isPlaying && (s_releasedForStep[keyCode] || s_releasedLatched[keyCode]);
    }
    // The mouse's edges were computed when this frame's state was published,
    // which is before the game phase this runs in.
    for (int index = 0; index < kMouseButtonCount; ++index)
    {
        s_mousePressedForStep[index] = isPlaying && (s_mousePressedForStep[index] || s_mousePressed[index]);
        s_mouseReleasedForStep[index] = isPlaying && (s_mouseReleasedForStep[index] || s_mouseReleased[index]);
    }

    PromoteLatchedKeyEdges();
}

void Input::BeginBehaviourStep(bool firstSubstepOfFrame)
{
    if (firstSubstepOfFrame)
    {
        // Promote the edges kept for the substep loop exactly once per frame
        // that runs a substep, then forget them so the same tap is not seen
        // again on a later frame.
        s_pressedInStep = s_pressedForStep;
        s_releasedInStep = s_releasedForStep;
        s_pressedForStep.fill(false);
        s_releasedForStep.fill(false);
        s_mousePressedInStep = s_mousePressedForStep;
        s_mouseReleasedInStep = s_mouseReleasedForStep;
        s_mousePressedForStep.fill(false);
        s_mouseReleasedForStep.fill(false);
    }
    else
    {
        // Later substeps of the same frame: an edge is a per-tap event, so it
        // fires on the first substep only (this is what prevents a double-jump
        // on a 2-substep frame). Held state (s_keyDown) is left untouched.
        s_pressedInStep.fill(false);
        s_releasedInStep.fill(false);
        s_mousePressedInStep.fill(false);
        s_mouseReleasedInStep.fill(false);
    }
}

bool Input::IsKeyDown(int keyCode)
{
    return IsGameInputAllowed() && Editor::IsKeyDown(keyCode);
}

bool Input::WasPressed(int keyCode)
{
    return IsGameInputAllowed() && IsKeyInRange(keyCode) && s_pressedActive[keyCode];
}

bool Input::WasReleased(int keyCode)
{
    return IsGameInputAllowed() && IsKeyInRange(keyCode) && s_releasedActive[keyCode];
}

bool Input::WasPressedInStep(int keyCode)
{
    return IsGameInputAllowed() && IsKeyInRange(keyCode) && s_pressedInStep[keyCode];
}

bool Input::WasReleasedInStep(int keyCode)
{
    return IsGameInputAllowed() && IsKeyInRange(keyCode) && s_releasedInStep[keyCode];
}

double Input::MouseX()
{
    return IsGameInputAllowed() ? Editor::MouseX() : kParkedPointer;
}

double Input::MouseY()
{
    return IsGameInputAllowed() ? Editor::MouseY() : kParkedPointer;
}

bool Input::IsMouseDown(MouseButton button)
{
    return IsGameInputAllowed() && Editor::IsMouseDown(button);
}

bool Input::WasMousePressed(MouseButton button)
{
    return IsGameInputAllowed() && IsMouseButtonInRange(button) && s_mousePressed[static_cast<int>(button)];
}

bool Input::WasMouseReleased(MouseButton button)
{
    return IsGameInputAllowed() && IsMouseButtonInRange(button) && s_mouseReleased[static_cast<int>(button)];
}

bool Input::WasMousePressedInStep(MouseButton button)
{
    return IsGameInputAllowed() && IsMouseButtonInRange(button) && s_mousePressedInStep[static_cast<int>(button)];
}

bool Input::WasMouseReleasedInStep(MouseButton button)
{
    return IsGameInputAllowed() && IsMouseButtonInRange(button) && s_mouseReleasedInStep[static_cast<int>(button)];
}

double Input::ScrollDelta()
{
    return IsGameInputAllowed() ? Editor::ScrollDelta() : 0.0;
}

void Input::RequestPointerCapture()
{
    s_pointerCaptureRequested = true;
}

bool Input::IsPointerCaptured()
{
    return IsGameInputAllowed() && s_pointerCaptured;
}

double Input::LookDeltaX()
{
    return IsPointerCaptured() ? s_lookDeltaX : 0.0;
}

double Input::LookDeltaY()
{
    return IsPointerCaptured() ? s_lookDeltaY : 0.0;
}

bool Input::TakePointerCaptureRequest()
{
    s_lastPointerCaptureRequest = s_pointerCaptureRequested;
    s_pointerCaptureRequested = false;
    return s_lastPointerCaptureRequest;
}

void Input::PublishPointerCapture(bool captured, double lookDeltaX, double lookDeltaY)
{
    s_pointerCaptured = captured;
    s_lookDeltaX = captured ? lookDeltaX : 0.0;
    s_lookDeltaY = captured ? lookDeltaY : 0.0;
}

void Input::PublishGamepadState(const GamepadState& state)
{
    for (int index = 0; index < kGamepadButtonCount; ++index)
    {
        bool isDown = state.isConnected && state.buttons[index];
        s_gamepadPressed[index] = isDown && !s_gamepad.buttons[index];
        s_gamepadReleased[index] = !isDown && s_gamepad.buttons[index];
        s_gamepad.buttons[index] = isDown;
    }
    for (int index = 0; index < kGamepadAxisCount; ++index)
    {
        s_gamepad.axes[index] = state.isConnected ? state.axes[index] : 0.0f;
    }
    s_gamepad.isConnected = state.isConnected;
    if (state.isConnected)
    {
        s_gamepad.kind = state.kind;
    }
}

GamepadKind Input::LastGamepadKind()
{
    return s_gamepad.kind;
}

void Input::RumbleGamepad(float low, float high)
{
    if (IsGameInputAllowed())
    {
        s_rumbleLow = std::max(s_rumbleLow, low);
        s_rumbleHigh = std::max(s_rumbleHigh, high);
    }
}

void Input::TakeGamepadRumble(float& outLow, float& outHigh)
{
    outLow = std::clamp(s_rumbleLow, 0.0f, 1.0f);
    outHigh = std::clamp(s_rumbleHigh, 0.0f, 1.0f);
    s_lastRumbleLow = outLow;
    s_lastRumbleHigh = outHigh;
    s_rumbleLow = 0.0f;
    s_rumbleHigh = 0.0f;
}

void Input::ReadGamepadRumble(float& outLow, float& outHigh)
{
    outLow = s_lastRumbleLow;
    outHigh = s_lastRumbleHigh;
}

void Input::PublishWindowFocus(bool isFocused)
{
    s_isWindowFocused = isFocused;
}

bool Input::IsWindowFocused()
{
    return s_isWindowFocused;
}

bool Input::IsGamepadConnected()
{
    return IsGameInputAllowed() && s_gamepad.isConnected;
}

bool Input::IsGamepadButtonDown(GamepadButton button)
{
    return IsGameInputAllowed() && IsGamepadButtonInRange(button) && s_gamepad.buttons[static_cast<int>(button)];
}

bool Input::WasGamepadButtonPressed(GamepadButton button)
{
    return IsGameInputAllowed() && IsGamepadButtonInRange(button) && s_gamepadPressed[static_cast<int>(button)];
}

bool Input::WasGamepadButtonReleased(GamepadButton button)
{
    return IsGameInputAllowed() && IsGamepadButtonInRange(button) && s_gamepadReleased[static_cast<int>(button)];
}

float Input::GamepadAxisValue(GamepadAxis axis)
{
    int index = static_cast<int>(axis);
    if (!IsGameInputAllowed() || index < 0 || index >= kGamepadAxisCount)
    {
        return 0.0f;
    }
    return s_gamepad.axes[index];
}

const char* Input::GamepadButtonName(GamepadButton button)
{
    static const char* const kNames[kGamepadButtonCount] = {
        "a",          "b",           "x",      "y",         "leftBumper", "rightBumper", "back", "start",
        "guide",      "leftThumb",   "rightThumb", "dpadUp", "dpadRight", "dpadDown",    "dpadLeft"};
    return IsGamepadButtonInRange(button) ? kNames[static_cast<int>(button)] : "";
}

const char* Input::GamepadKindName(GamepadKind kind)
{
    static const char* const kNames[static_cast<int>(GamepadKind::Count)] = {"xbox", "playstation", "nintendo"};
    const int index = static_cast<int>(kind);
    return (index >= 0 && index < static_cast<int>(GamepadKind::Count)) ? kNames[index] : "";
}

const char* Input::GamepadAxisName(GamepadAxis axis)
{
    static const char* const kNames[kGamepadAxisCount] = {"leftX",  "leftY",       "rightX",
                                                         "rightY", "leftTrigger", "rightTrigger"};
    int index = static_cast<int>(axis);
    return (index >= 0 && index < kGamepadAxisCount) ? kNames[index] : "";
}

bool Input::IsGameInputAllowed()
{
    // The view comes first and is not negotiable: a game that is running is
    // still not being played while the editor is looking at it from the Scene
    // view. Then Play, which is what brings a game to life at all — stopped, it
    // is on show in its own view and handed nothing.
    return s_gameViewActive && g_isPlaying.load() && !s_textInputFocused;
}

bool Input::Editor::IsKeyDown(int keyCode)
{
    return IsKeyInRange(keyCode) && s_keyDown[keyCode];
}

bool Input::Editor::IsCommandKeyDown()
{
    // GLFW's key codes, the same on every platform.
#ifdef __APPLE__
    const int leftCommandKey = 343;
    const int rightCommandKey = 347;
#else
    const int leftCommandKey = 341;
    const int rightCommandKey = 345;
#endif
    return IsKeyDown(leftCommandKey) || IsKeyDown(rightCommandKey);
}

double Input::Editor::MouseX()
{
    return s_mouseX;
}

double Input::Editor::MouseY()
{
    return s_mouseY;
}

bool Input::Editor::IsMouseDown(MouseButton button)
{
    return IsMouseButtonInRange(button) && s_mouseDown[static_cast<int>(button)];
}

double Input::Editor::ScrollDelta()
{
    return s_scrollDelta;
}

bool Input::Editor::IsPointerCaptured()
{
    return s_pointerCaptured;
}

bool Input::Editor::WasPointerCaptureRequested()
{
    return s_lastPointerCaptureRequest;
}

const GamepadState& Input::Editor::Gamepad()
{
    return s_gamepad;
}
