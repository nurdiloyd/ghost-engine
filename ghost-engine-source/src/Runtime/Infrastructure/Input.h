#pragma once

// Main-thread-only static facade over keyboard and mouse state, in the style of
// Time.h.
// EVERYTHING here runs on the main thread: the producers (the GLFW key callback
// in EditorUI and the agent server's key replay in AgentServer::ProcessEvents,
// both drained in the editor phase) and the consumers (a hosted game's Update,
// and the behaviours SceneService dispatches, both in the game phase) never
// overlap, so no locking is needed.
//
// State is built ENTIRELY from RecordKey() events — never glfwGetKey polling.
// Remotely injected keys (the agent server's /input endpoint) never satisfy
// polling, so a polling implementation would make the game unplayable by the AI
// agent that drives Ghost Engine.
// The three buttons the editor and a hosted game can tell apart. Values are the
// facade's own, not GLFW's, so this header stays free of GLFW.
enum class MouseButton
{
    Left = 0,
    Middle = 1,
    Right = 2,
    Count = 3
};

// A gamepad (sands-engine.md E1b): its buttons and axes in the order of
// GLFW's standard mapping, which an Xbox pad's names follow; the values are
// the facade's own, so this header stays free of GLFW.
enum class GamepadButton
{
    A = 0,
    B,
    X,
    Y,
    LeftBumper,
    RightBumper,
    Back,
    Start,
    Guide,
    LeftThumb,
    RightThumb,
    DpadUp,
    DpadRight,
    DpadDown,
    DpadLeft,
    Count
};

enum class GamepadAxis
{
    LeftX = 0,
    LeftY,
    RightX,
    RightY,
    LeftTrigger,
    RightTrigger,
    Count
};

// Whose names a pad's buttons go by. The four on its face are the same four
// places on every one of them: A here is the nearest, whatever is written on it.
enum class GamepadKind
{
    Xbox = 0,
    PlayStation,
    Nintendo,
    Count
};

// One gamepad as a frame finds it. A stick's axis runs from -1 to 1, right
// and down positive, as the pad reports it: no dead zone is taken off here,
// that is the game's to choose. A trigger runs from 0, let go, to 1.
struct GamepadState
{
    bool isConnected = false;
    GamepadKind kind = GamepadKind::Xbox;
    bool buttons[static_cast<int>(GamepadButton::Count)] = {};
    float axes[static_cast<int>(GamepadAxis::Count)] = {};
};

class Input
{
public:
    // Largest key code this facade tracks. GLFW_KEY_LAST is 348; a plain integer
    // cap keeps GLFW out of this header.
    static constexpr int MaxKeyCode = 512;

    // Feed a raw key event. action follows GLFW: 0 = release, 1 = press,
    // 2 = repeat. Press sets the held state and latches a pressed edge; release
    // clears the held state and latches a released edge; repeat is ignored (it
    // would otherwise re-fire pressed() on OS key-repeat).
    static void RecordKey(int keyCode, int action);

    // Published once per frame by the editor so that read-time gating knows
    // whether a text field is currently capturing keystrokes.
    static void PublishTextInputFocus(bool focused);

    // Published once per frame by the editor, with the pointer state it has
    // already resolved (remote agent input or the real cursor — the game must
    // not care which). Button EDGES are computed here against the previous
    // frame's state, which is why this must be called exactly once per frame.
    //
    // The position is in window POINTS, top-left origin, the same coordinates
    // the editor's GUI and GameViewport::panel* use.
    static void PublishMouseState(double positionX, double positionY,
                                  bool leftDown, bool middleDown, bool rightDown,
                                  double scrollDelta);

    // Published once per frame: whether the viewport is showing the game's own
    // view. The Scene view is the editor's surface — a camera to look at the
    // world from while working on it — so nothing of the game's reads input
    // there, however live the game otherwise is. A player publishes true: it has
    // no other view.
    static void PublishGameViewActive(bool active);

    // Called once per frame by GameHost, before the active game's Update, for
    // every game: promotes latched keyboard edges into the frame's, which a
    // game reads once a frame with WasPressed, and keeps them, while a game is
    // being played, for a substep loop's first substep (BeginBehaviourStep).
    static void BeginGameFrame();

    // Called once per fixed substep by a game that steps in substeps — the AI
    // scene's world, a SceneGame's — before its behaviours run. On the FIRST
    // substep of a frame that runs at least one substep, the edges
    // BeginGameFrame kept since the last such substep become the step's
    // (WasPressedInStep), so a tap in a frame that runs no substep is seen by
    // the next one that does; on later substeps of the same frame the step's
    // edges are cleared, so one tap fires Pressed or Released exactly once.
    // The frame's edges (WasPressed) are never touched here: a game that
    // reads them in its Update after stepping sees each tap once, in its frame,
    // however many substeps that frame ran. Held state (IsDown) is left
    // untouched throughout.
    static void BeginBehaviourStep(bool firstSubstepOfFrame);

    // Read side: what a game is handed of the player's input, behaviours and a
    // hosted game alike. Every one of these answers only while
    // IsGameInputAllowed() — otherwise keys and buttons read as up, edges as
    // not fired, the wheel as still and the pointer as parked off the window,
    // at (-1, -1), where no panel's hit test can find it. Raw state is still
    // recorded underneath, so nothing gets stuck when the gate opens while a
    // key is held.
    //
    // The gate is here rather than at each caller so that a game which forgets
    // it cannot exist: the first one that did built roads in the Scene view. A
    // game still weighs, on top of this, what the facade knows nothing about,
    // such as whether the pointer is over its own HUD.
    static bool IsKeyDown(int keyCode);
    // A tap, in the frame it was made in: what a game's Update reads.
    static bool WasPressed(int keyCode);
    static bool WasReleased(int keyCode);
    // A tap, in the first substep that runs from the frame it was made in on:
    // what a behaviour reads (BeginBehaviourStep).
    static bool WasPressedInStep(int keyCode);
    static bool WasReleasedInStep(int keyCode);

    static double MouseX();
    static double MouseY();
    static bool IsMouseDown(MouseButton button);
    static bool WasMousePressed(MouseButton button);
    static bool WasMouseReleased(MouseButton button);

    // The mouse's edges as a substep loop's behaviours read them, kept from
    // the frame they happened in for the first substep that runs and cleared
    // on later substeps of the same frame — what WasPressedInStep is for keys. The
    // per-frame edges above would let a click land in a frame that runs no
    // substep, or fire twice in one that runs two.
    static bool WasMousePressedInStep(MouseButton button);
    static bool WasMouseReleasedInStep(MouseButton button);

    // Wheel notches accumulated this frame; positive is scroll up. Zero on a
    // frame with no wheel events.
    static double ScrollDelta();

    // ---- Mouse look (sands-engine.md E1a) ----------------------------------
    //
    // A game that turns its camera with the mouse asks for the pointer from its
    // Update, every frame it wants it. The host (the editor, a player) decides
    // at the start of the next frame whether the pointer is the game's: it then
    // hides the cursor, holds it in place, and hands over the mouse's motion
    // instead of its place. The game never captures anything itself, so it
    // cannot keep the user's cursor once the host gives it back. In the editor
    // that takes a click on the Game view, and the user's Escape or the window
    // losing focus gives it back.
    static void RequestPointerCapture();

    // Whether the pointer is the game's: held by the host for a game that
    // asked, or an agent's while it holds the lock and the game asks. While it
    // is, MouseX/MouseY are the centre of the Game view, where a crosshair is,
    // and the buttons are still the mouse's.
    static bool IsPointerCaptured();

    // How far the mouse moved since the last frame while the pointer is the
    // game's, in window points, right and down positive. An agent's /input
    // "look" lands here too. Zero while the pointer is not the game's.
    static double LookDeltaX();
    static double LookDeltaY();

    // The host's side, once per frame before the game phase: whether the game
    // asked during the last one (which forgets the request), then what was
    // decided and how far the mouse moved.
    static bool TakePointerCaptureRequest();
    static void PublishPointerCapture(bool captured, double lookDeltaX, double lookDeltaY);

    // ---- Gamepad (sands-engine.md E1b) -------------------------------------
    //
    // Published once per frame by the host, before the game phase, as the
    // mouse is: the first connected pad with a standard mapping while the
    // window has the focus, or what an agent holds down by /input "gamepad"
    // while it has the lock (AgentServer::PublishGamepad merges the two). The
    // buttons' edges are computed here against the last frame's state, which
    // is why this is called exactly once per frame.
    static void PublishGamepadState(const GamepadState& state);

    // The read side, gated as the keys and the mouse are: while the game is
    // not being played no pad is connected, nothing is down and every axis is
    // at rest.
    static bool IsGamepadConnected();
    static bool IsGamepadButtonDown(GamepadButton button);
    static bool WasGamepadButtonPressed(GamepadButton button);
    static bool WasGamepadButtonReleased(GamepadButton button);
    static float GamepadAxisValue(GamepadAxis axis);

    // The kind of the pad last connected, kept when it goes: what a prompt
    // names its buttons by.
    static GamepadKind LastGamepadKind();

    // "a", "leftBumper", "dpadUp"; "leftX", "rightTrigger"; "playstation": the
    // names /input and get_state use for a button, an axis and a kind. Empty
    // past the last.
    static const char* GamepadButtonName(GamepadButton button);
    static const char* GamepadAxisName(GamepadAxis axis);
    static const char* GamepadKindName(GamepadKind kind);

    // The pad's motors, the low, heavy one and the high, light one, 0 to 1. A
    // game asks from its Update, every frame it wants them, as it asks for the
    // pointer: the strongest asked for in a frame is what is felt, and with
    // nothing asked they are still, so none is left turning by a game that was
    // paused, stopped or left behind.
    static void RumbleGamepad(float low, float high);
    // The host's side, once per frame after the game phase: what was asked,
    // which it forgets; nothing while the game is not being played.
    static void TakeGamepadRumble(float& outLow, float& outHigh);
    static void ReadGamepadRumble(float& outLow, float& outHigh);

    // Whether the window is in front, published once per frame by the host: a
    // game may fall silent while its player is somewhere else.
    static void PublishWindowFocus(bool isFocused);
    static bool IsWindowFocused();

    // True only while the game is being played: the Game view is up, Play is
    // on and no text field is focused. A player has all three from boot. A
    // stopped game is on show, not in charge: it is drawn, and its HUD with
    // it, but it is handed nothing, the way an editor's game view takes no
    // input until Play. The reads above consult this themselves; a game asks
    // it only to know whether it is live.
    static bool IsGameInputAllowed();

    // The devices as they are, gate or no gate, for the editor's own use. The
    // Scene view's navigation reads these: flying the editor camera is not
    // gameplay, and happens exactly when the reads above refuse. Nothing of a
    // game's has any business here.
    struct Editor
    {
        static bool IsKeyDown(int keyCode);
        // The key editor shortcuts are chorded with: Command on macOS, Control
        // everywhere else (windows-port.md D7). Read from the latched keys, so
        // an agent's injected key counts as a real one does.
        static bool IsCommandKeyDown();
        static double MouseX();
        static double MouseY();
        static bool IsMouseDown(MouseButton button);
        static double ScrollDelta();
        // The host's last decision and the request it was made on, for
        // get_state to report.
        static bool IsPointerCaptured();
        static bool WasPointerCaptureRequested();
        // The pad as it was last published, for get_state to report.
        static const GamepadState& Gamepad();
    };
};
