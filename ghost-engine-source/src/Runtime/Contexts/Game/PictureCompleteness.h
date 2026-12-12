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
