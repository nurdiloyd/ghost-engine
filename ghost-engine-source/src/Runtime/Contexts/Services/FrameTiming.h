#pragma once
#include "Contexts/Services/CommandRegistry.h"

#include <nlohmann/json.hpp>
#include <string>
#include <string_view>

// What a whole frame of the application costs, and its parts
// (editor-performance.md M0): where RenderTiming prices the game's picture,
// this prices everything around it, the editor's UI first. get_state's
// `frame` gives the last second; the `measure_frame` command measures a
// window of its own and answers when it is over.
//
// A frame runs from one swap's end to the next's (GLBridge::SwapBuffers),
// as TimeService::NoteSwap counts it: its WORK, to the moment the frame is
// handed over; the PRESENT, a tab handing its picture to its window's shell
// (TabFrame::PresentFrame); the SWAP, which holds the wait for the display;
// and the INTERVAL, all of them.
//
// Inside the work, SECTIONS: a scope timer each, nested as RenderTiming's
// passes nest (a part inside its whole), named by whoever runs the code: the
// app's and the game's services by their class (ServiceLocator::UpdateAll),
// the editor's parts by the editor. Each is a CPU time, from two reads of
// the steady clock, so it costs nothing a frame can show; the top-level
// ones together are the frame's work less what runs outside every service
// (the events polled after the swap, `outsideSections`).
//
// What only a measurement collects, since it costs a little on every call:
// the GL calls each section makes (draws, uniforms, programs bound, buffer
// and texture uploads), counted by putting a counting function in glad's
// table in the driver's place for the measurement's window (the way
// RenderTiming counts the game's draws), and every frame's GPU time. Outside
// one, one frame in 32 is timed on the GPU, as RenderTiming does.
//
// The GPU's time is elapsed time on its own clock between GL_TIMESTAMPs: at
// the frame's start (the last swap's end), around the game's picture
// (RenderTiming's BeginGameDraw and EndGameDraw), before the present and
// before the swap. So the UI's GPU time is the frame's span less the game's,
// and it includes whatever the GPU waited for the CPU inside it: on a frame
// the GPU keeps up with, it is closer to the CPU's time than to the GPU's
// work, and grows with the pixels only where the GPU's fill decides it. A
// Mac's OpenGL gives the timestamp no bits, and there is no GPU number.
//
// COUNTS are numbers a host hands in for a frame by name (BendGUI's panels,
// text strings and wrapped lines, which the runtime cannot see): summed over
// the frame, reported as the sections are.
//
// `GHOST_FRAME_TIMING=off` in an application's environment turns the
// sections, the counts and the GPU's stamps off (what M0's own check
// compares against); the frame's work, present, swap and interval are kept.
//
// MAIN THREAD ONLY, like every GL call. Kept out of every header a game
// module includes.
namespace FrameTiming
{
    // A section of the frame's work: `name` is a string literal, or another
    // string that lives as long as the application, kept by its pointer.
    void BeginSection(const char* name);
    void EndSection();

    // A section for as long as this stands.
    class Section
    {
    public:
        explicit Section(const char* name)
        {
            BeginSection(name);
        }

        ~Section()
        {
            EndSection();
        }

        Section(const Section&) = delete;
        Section& operator=(const Section&) = delete;
    };

    // A number of this frame's, by name, summed with any other given the
    // same name in the frame.
    void AddCount(std::string_view name, long long value);

    // One question the driver was asked (GLStateShadow), counted while a
    // measurement counts the GL's calls (`glCalls.stateReads`).
    void CountStateRead();

    // The window's swap: `workMilliseconds` from the last swap's end to the
    // frame's hand-over, then the present and the swap's own, and the
    // interval from the last swap's end to this one's. Called before the
    // present begins (BeforePresent) and once the swap is over (EndFrame),
    // which begins the next frame.
    void BeforePresent();
    void BeforeSwap();
    void EndFrame(double workMilliseconds, double presentMilliseconds, double swapMilliseconds,
                  double intervalMilliseconds);

    // The game's picture, inside the frame (RenderTiming's span): stamped on
    // the GPU, so its time can be taken off the UI's.
    void BeginGameDraw();
    void EndGameDraw();

    // The last second of frames, as get_state's `frame` reports them.
    nlohmann::json Describe();

    // Measure the frames from now for `seconds`, the swap's wait for the
    // display off for the window when `vsync` is false (put back after), and
    // answer `reply` once the window is over and the GPU has answered for
    // its frames. False, with why, when a measurement is already running.
    bool StartMeasurement(double seconds, bool vsync, CommandReply reply, std::string& outReason);

    // Fail a running measurement.
    void CancelMeasurement(const std::string& why);

    // Give the GL queries back and the driver's functions to glad, while the
    // context is still current.
    void Release();

    // How long since a moment of the steady clock, in milliseconds: what the
    // editor's actions say they took (M0 f).
    double MillisecondsSince(long long steadyNanoseconds);
    long long SteadyNanoseconds();
}
