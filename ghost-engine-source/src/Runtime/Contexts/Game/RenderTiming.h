#pragma once
#include "Contexts/Services/CommandRegistry.h"

#include <nlohmann/json.hpp>
#include <string>

// How long the game's picture takes: what a renderer's change is accepted on,
// rather than on a look (path-tracing.md M0). get_state's `game.render` gives
// the last second of frames (and of GPU times, the last 60 frames timed); the
// `measure_render` command measures a window of its own, from the moment it is
// asked, and answers when the window is over.
//
// GameHost brackets the game's picture with BeginGameDraw and EndGameDraw —
// from the target's clear, through IGame::Render and the editor's overlay, to
// the resolve. Three numbers a frame:
//
// - the GPU time of that span: a GL_TIME_ELAPSED query, read back only once
//   the GPU says it has answered, a frame or two later, so the CPU never
//   waits on its answer. Ending one does make Apple's GL hand the GPU the
//   frame's work so far and wait for room in its queue, which keeps the CPU
//   and the GPU from working at once (about 2 ms of Sands' P3 frame,
//   sands-engine.md E19c), so one frame in 32 is timed, and every frame of a
//   measurement only when it asks for the GPU's time. The span runs to the
//   resolve because Apple's GPUs are
//   tiled: a render pass is carried out when it ends, and the target's pass
//   ends at the resolve, so a query stopped after IGame::Render timed almost
//   nothing (0.01-0.06 ms where the whole span is 1.7-2.3 ms, measured
//   2026-10-21). One query, never one per pass: macOS gives GL_TIMESTAMP no
//   bits, and a TIME_ELAPSED query begun inside another is an error. A GL
//   pass that waits on other GPU work (the path tracer's Metal frame, from
//   path-tracing.md M1) counts the wait;
// - the CPU time of the same span. A measurement asked to `finish` waits for
//   the GPU (glFinish) on both sides of the span, so its CPU time is the
//   GPU's real time too: what checks the query;
// - the interval from one frame's start to the next, on a clock nothing
//   clamps (Time's delta replaces anything over 0.1 s). Vsync does not
//   always hold it to the display's rate (3.3 ms was measured on 2026-10-21,
//   vsync on), so it is an interval, not the display's rate.
//
// MAIN THREAD ONLY, with the context current, like every GL call. Kept out of
// GameHost.h, which a game module includes, so a module sees nothing new.
namespace RenderTiming
{
    // Start timing the game's picture: a target `width` x `height` pixels, at
    // (`x`, `y`) in the window's framebuffer counted from its top-left corner,
    // as a screenshot counts pixels.
    void BeginGameDraw(int x, int y, int width, int height);

    // Stop timing it, once the target is resolved.
    void EndGameDraw();

    // A pass of the game's picture, between BeginGameDraw and EndGameDraw
    // (graphics-quality.md M0): the sky, a cascade of the sun's shadow, what
    // is opaque, the post pass. `name` is a string literal, kept by its
    // pointer. Passes nest, a part inside its whole. For each pass of a
    // frame: the draw calls and the vertices handed to the GPU in it, every
    // frame; and its GPU time on the frames whose whole span is timed, by a
    // GL_TIMESTAMP at each end, where the driver keeps one (Windows; a Mac's
    // OpenGL gives the timestamp no bits, so its passes are counted and not
    // timed). Each is also a debug group of the driver's (KHR_debug), so a
    // frame captured in a graphics debugger reads as the same list. Outside
    // a game's draw a pass is its debug group and nothing more.
    void BeginPass(const char* name);
    void EndPass();

    // A pass for as long as this stands.
    class Pass
    {
    public:
        explicit Pass(const char* name)
        {
            BeginPass(name);
        }

        ~Pass()
        {
            EndPass();
        }

        Pass(const Pass&) = delete;
        Pass& operator=(const Pass&) = delete;
    };

    // The last second of frames, as get_state reports them: each number's
    // median, 95th percentile, largest and mean; null until a frame is in.
    // With them the last frame's passes in the order they were drawn, each
    // with its depth (0 a whole pass, 1 a part of the one before it), its
    // draw calls and vertices in that frame and its GPU time over the frames
    // timed, and the frame's draw calls and vertices in all.
    nlohmann::json Describe();

    // How many frames a second the game's picture was drawn at over the last
    // second of frames: their count over the intervals they took, so a long
    // frame weighs as long as it lasted. 0 until two frames are in. What the
    // editor writes in the Game view's corner.
    double FramesPerSecond();

    // Measure the frames drawn from now for `seconds`, each timed on the GPU
    // when `timesGpu` is set and none when not (the frame as a player has
    // it), waiting for the GPU on both sides of each when `finish` is set,
    // and answer `reply` with what they took once the window is over and the
    // GPU has answered for all of them. False, with why, when a measurement
    // is already running.
    bool StartMeasurement(double seconds, bool finish, bool timesGpu, CommandReply reply, std::string& outReason);

    // Fail a running measurement: the game it was timing is going away.
    void CancelMeasurement(const std::string& why);

    // Give the GL queries back, while the context is still current.
    void Release();
}
