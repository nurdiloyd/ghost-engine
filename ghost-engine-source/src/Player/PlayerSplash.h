#pragma once

#include "Infrastructure/TextureLoader.h"
#include "Infrastructure/WindowPainter.h"

#include <glm/glm.hpp>

#include <string>

// The opening a shipped game shows before itself: the engine's logo, then
// the studio's card where the game's manifest names one. The engine's is the
// logo in white on black: 34 level lines with "GHOST ENGINE" under them. The
// lines are thin from the first frame, and then grow thicker where someone
// stands behind them, from the shoulders up, until the person is there. Then
// the player loads the game behind the last card, held still, and the game's
// first frame takes its place at once (PlayerMain). A sound of its own plays
// with it: three soft mallet hits rising, one as the person is half there and
// two as they are whole, the first and the last left to ring, on the
// interface bus, rung out into the game if the load is quick; a skipped intro
// plays none it had not reached.
//
// Drawn by the runtime's painter (WindowPainter, game-ui.md D8) over the whole
// window, from the pictures in the player's assets/splash, both made from the
// logo (assets/logo/ghost-engine-logo-white.svg): splash-lines.png, a row a
// line, how thick each is along it, and splash-name.png, the lettering as
// distances from its outline, so both are sharp at any size; the face of the
// line said under a long load, Gabarito Bold, copied there from the
// editor's fonts when the player is built; and splash-sound.wav and
// splash-sound-long.wav. Main thread only.
//
// The studio's card is the project's: its manifest's "studioSplash", a logo
// (a PNG of the project's, drawn in its own colours at its own aspect) on a
// background colour, which takes the engine's card's place at once when that
// has played, and stays until the game's first frame (PlayerMain). Where it
// names a sound, that plays once as the card comes, on the same bus, and rings
// out into the load; an intro skipped before the card plays none.
class PlayerSplash
{
public:
    // Frees the sounds once they have finished playing, and the pictures and
    // the face at once: it is let go on the main thread, with the window's GL
    // context current.
    ~PlayerSplash();

    // Before Begin: the studio's card, played after the engine's. The logo is
    // a PNG's absolute path, and the sound a clip's (AudioService::LoadClip),
    // empty for a card without one.
    void UseStudioCard(const std::string& logoPath, glm::vec4 background, const std::string& soundPath);

    // Once, as its first frame is shown: its sounds are loaded.
    void Begin();

    // Once a frame, before Draw: how far the animation moves, and each of the
    // sound's hits played as it is reached. A step is held to a frame's worth
    // while the engine's card moves, so a slow first frame does not skip the
    // person's coming; the studio's card stands as long as it says, however
    // few frames that is.
    void Advance(float seconds);

    // A key or a click during the intro: it ends now, the studio's card
    // shown whole where there is one, and the game loads.
    void Skip();

    // Whether what is left of the intro stands still: the engine's card,
    // which moves, has played, and the studio's after it is one picture. A
    // frame may be held then with nothing to see of it.
    bool IsStill() const;

    // Whether the intro has played, so the game may be loaded behind it.
    bool IsIntroOver() const;

    // Over the whole window, `windowWidth` by `windowHeight` points on
    // `framebufferWidth` by `framebufferHeight` pixels.
    void Draw(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight);

    // The last card held while the game is read behind it, `seconds` since
    // the intro ended: three dots at the foot of the window that take turns
    // to brighten, coming in once the wait is long enough to be one, and over
    // them `note` while it is not empty, a line of why the wait is long.
    void DrawLoading(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight, float seconds,
                     const std::string& note, float noteShare);

private:
    // The engine's card and the studio's after it, in seconds.
    float IntroLength() const;
    // `pixelsPerPoint` framebuffer pixels to a point: the logo's lines are
    // laid on whole pixels.
    void DrawEngineCard(float windowWidth, float windowHeight, float pixelsPerPoint);
    void DrawStudioCard(float windowWidth, float windowHeight);

    float introTime = 0.0f;

    bool hasStudioCard = false;
    std::string studioLogoPath;
    glm::vec4 studioBackground = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
    std::string studioSoundPath;
    // Read once, on the studio card's first frame; a logo that would not read
    // stays invalid and leaves the card its colour alone.
    bool hasReadStudioLogo = false;
    TextureLoader::Texture studioLogo;

    WindowPainter painter;
    bool hasEngineCardAssets = false;
    TextureLoader::Texture linesImage;
    TextureLoader::Texture nameImage;
    // The face of the line under a long load, the painter's handle; -1 until
    // one is said, and when it would not read, and the line is left out.
    int noteFont = -1;
    // AudioService's ClipIds for the short hit and the long one; -1, its
    // InvalidClip, until Begin.
    int soundClip = -1;
    int longSoundClip = -1;
    // How many of the sound's hits have been played, or passed over by a skip.
    int hitsPlayed = 0;
    // The studio card's own sound, and whether it has been played or passed
    // over; the clip stays invalid where the card names none.
    int studioSoundClip = -1;
    bool isStudioSoundDone = false;
};
