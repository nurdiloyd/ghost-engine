#pragma once

#include <glm/glm.hpp>

#include <memory>

// The three dots at the foot of the splash while the game is read behind it,
// turned by the system's compositor rather than by the player's frames.
//
// Behind the splash the main thread may stand for seconds in one GL call: the
// driver compiles a first start's programs under a lock every GL call of the
// process waits on, whichever thread makes it, so dots drawn with GL stand
// still just when they are there to say that the game does not. These are
// handed to Windows once (DirectComposition), their whole movement with them,
// and need nothing of the process after that. They lie over the window's own
// picture, so what reads the framebuffer (an agent's screenshot) has none.
//
// Where there is no such compositor (a Mac, a Windows that refuses one) Show
// answers false and the splash draws them itself. Main thread only.
class LoadingDots
{
public:
    // Their movement, the same whoever draws them: nothing for the first
    // moment, since a wait shorter than it is none, then come in; each dot
    // between its faintest and its brightest, a fifth of a turn after the one
    // before it.
    static constexpr float AppearAfterSeconds = 0.8f;
    static constexpr float AppearSeconds = 0.4f;
    static constexpr float TurnsPerSecond = 0.8f;
    static constexpr float TurnBetweenDots = 0.2f;
    static constexpr float FaintestShare = 0.18f;
    static constexpr float TurningShare = 0.5f;
    static constexpr int Count = 3;

    // In the window's own pixels: the middle dot's middle, from one middle to
    // the next, and a dot's radius.
    struct Layout
    {
        glm::vec2 middle = glm::vec2(0.0f);
        float spacing = 0.0f;
        float radius = 0.0f;

        bool operator==(const Layout& other) const
        {
            return middle == other.middle && spacing == other.spacing && radius == other.radius;
        }
    };

    LoadingDots();
    // Takes them off the window.
    ~LoadingDots();
    LoadingDots(const LoadingDots&) = delete;
    LoadingDots& operator=(const LoadingDots&) = delete;

    // Over `systemWindow` (Windows' HWND) in `ink`, the wait counted from now.
    bool Show(void* systemWindow, const glm::vec3& ink, const Layout& layout);
    bool IsShown() const;
    // For a window that changed its size; nothing where they stand so already.
    void Place(const Layout& layout);

private:
    struct Parts;
    std::unique_ptr<Parts> parts;
};
