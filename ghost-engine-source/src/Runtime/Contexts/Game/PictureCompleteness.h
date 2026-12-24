#pragma once

// Whether the game's last picture was drawn whole: every mesh, texture and
// sky it asked for there, rather than drawn without what is still being read
// off the main thread (AssetService, the first atmosphere SceneRenderer
// builds on AtmosphereBuilder's thread). What a player holds its splash for
// and what wait_for_assets answers on.
//
// GameHost brackets each game picture with BeginFrame and EndFrame; whoever
// draws less than was asked for says so with NoteMissing in between. MAIN
// THREAD ONLY. A file's state rather than a member of GameHost, whose header
// game modules compile against.
class PictureCompleteness
{
public:
    static void BeginFrame();
    static void NoteMissing();
    static void EndFrame();

    // The last picture's, and how many pictures have been drawn, so a waiter
    // can ask for one drawn after it began waiting.
    static bool WasLastFrameWhole();
    static unsigned long long FramesDrawn();
};

// Whether a game's first picture has settled: two frames in a row drawn whole,
// since a frame asks for the textures of the meshes the one before brought in,
// and none of its programs still being compiled ahead (GroundProgram, whose
// variant the frame after links). A player holds its splash until then, and an
// export takes the game's programs then. One of these for each wait, asked
// once after every frame drawn. MAIN THREAD ONLY.
class PictureSettling
{
public:
    bool HasSettled();
    // Whether the last frame was drawn whole and only a program is waited for.
    bool IsOnlyCompiling() const { return wholeInARow >= kWholeFrames; }

private:
    static constexpr int kWholeFrames = 2;
    int wholeInARow = 0;
    bool wasCompiling = false;
};
