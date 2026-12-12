#pragma once
#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <memory>
#include <string>

class GameRenderTarget;

// A player's frame interpolation (photoreal.md M7b): for a game whose scene
// asks for it ("camera": {"frameInterpolation": true}), a frame MetalFX makes
// between each two the game draws, shown before the second, so the screen
// changes twice for each frame the game draws, a frame later than it would.
//
// What it is made from: the two pictures as presented (the game target's
// resolved colour, every pass of the game in it), the second one's depth,
// and the motion of each of its pixels since the first — found from the depth
// and the two frames' cameras, so it is the camera's motion only: a thing
// moving across a still view is moved by MetalFX's own estimate between the
// two pictures, not by a vector of ours. The HUD is drawn over the frame
// between as it is over the frames the game draws, never warped.
//
// GL and Metal share the pictures through IOSurfaces, rows bottom-up on both
// sides, so GL's pixel coordinates are MetalFX's as they stand. GL is
// finished before MetalFX reads them, and MetalFX before GL shows its frame:
// the frame between costs that wait and its own work, and the frame after it
// waits for both and for one more refresh of the display.
//
// The editor never uses it: its chrome and its views are GL's, and a frame
// later is not what an editor is for. Windows and a Mac built without the
// Metal half have none (TakeFrame answers false). MAIN THREAD ONLY, with the
// GL context current.
class FrameInterpolation
{
public:
    FrameInterpolation();
    ~FrameInterpolation();

    // Takes in the picture just presented in `target`, drawn through `view`
    // and `projection` `seconds` after the one before; true when a frame
    // between the two is ready (PresentBetween). The first picture, one of a
    // new size, and the first after Reset make none.
    bool TakeFrame(const GameRenderTarget& target, const glm::mat4& view, const glm::mat4& projection,
                   double seconds);

    // The frame between copied into the bound draw framebuffer, its
    // bottom-left corner at the given pixel.
    void PresentBetween(int destinationX, int destinationY);

    // Forgets the last picture, so the next makes no frame between: the game
    // stopped asking, or the picture jumped.
    void Reset();

    // Gives the GL and Metal objects back, the context still current.
    void Release();

    // How long the last frame between held the frame after it: the time from
    // when the game's picture was done to when it was handed to the display,
    // measured by the player around its swaps.
    void NoteHeldMilliseconds(double milliseconds);

    // Frames made, and the medians of the last 120 waits: MetalFX's work and
    // the wait for GL before it, and the held time above.
    nlohmann::json Describe() const;

    // Writes the next three pictures — the one before, the frame between, the
    // one after — as before.png, between.png and after.png into `directory`,
    // top row first. False when there is no interpolation here.
    bool CaptureNext(const std::string& directory);

    struct Backend;

private:
    std::unique_ptr<Backend> backend;
};
