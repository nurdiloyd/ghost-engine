#pragma once
#include "Contexts/Services/CommandRegistry.h"

#include <glad/glad.h>

#include <string>

// capture_frames (path-tracing.md M4): the game's picture of N consecutive
// frames, each as GameHost resolved it (the game, its overlay and the
// editor's, before the HUD and the panel's corners), written as PNGs into a
// directory, while the game is stepped by exactly 1/60 s a frame whatever the
// wall clock says (TimeService::HoldFixedStep), so the same capture of a
// moving game shows the same frames. The answer names the first frame drawn
// while the game ran, which lines up two captures that pressed Play during
// them: the frames after it show the same steps.
//
// A frame's pixels are read into a pixel-pack buffer as it is presented and
// copied out a frame later, when the GPU has them, so no frame waits for its
// own; a joinable writer thread encodes and writes them (a PNG takes the
// better part of a second in a Debug build), and the capture is answered
// once the last is on disk. A frame is never skipped or doubled: every frame
// GameHost presents is one read, and an application frame that goes by
// without one (the game stepped, another screen of the editor in front of
// it) ends the capture. So do a change of the target's size, a reload, the
// game going, a view switch and Stop, with why — while frames are still to
// be read; once all are, the capture is answered when they are written. The
// files are RGB: the target's alpha is what blending left in it.
//
// MAIN THREAD ONLY, but for the writer, which touches only the frames it is
// handed. A file-level state rather than a member of GameHost, whose header
// game modules compile against.
class FrameCapture
{
public:
    // Starts a capture of `count` frames into `directory` (made when it is not
    // there), answering `reply` when they are written; false with why when one
    // is already running or the directory cannot be made.
    static bool Start(unsigned int count, const std::string& directory, CommandReply reply, std::string& outWhy);

    // After GameHost presented a frame from `resolvedFramebuffer`, of this
    // size, drawn while the game ran or not: reads it, hands the frame before
    // it to the writer, and answers the capture once every frame is written.
    static void AfterPresent(GLuint resolvedFramebuffer, int width, int height, bool isRunning);

    // Ends a running capture with why (the game went, a reload, a view
    // switch, Stop).
    static void Abort(const std::string& why);

    // Whether a capture is running.
    static bool IsRunning();

    // Waits for the writer and gives the GL objects back. Called while the
    // context is current.
    static void Shutdown();
};
