#pragma once

#include "Infrastructure/TextureLoader.h"
#include "Infrastructure/WindowPainter.h"
#include "LoadingDots.h"

#include <glm/glm.hpp>

#include <string>
#include <vector>

// The opening a shipped game shows before itself: the engine's logo, then
// the studio's card where the game's manifest names one. The engine's is the
// logo in white on black: 34 level lines with "GHOST ENGINE" under them. The
// lines are thin from the first frame, and then grow thicker where someone
// stands behind them, from the shoulders up, until the person is there. Then
// the player loads the game behind the last card, held still, and the game's
// first frame takes its place at once (PlayerMain). A sound of its own plays
// with it, on the interface bus, from its first frame on screen: a low weight
// that comes down on the room as the person comes, and stops dead just before
// they are whole. The logo stands in silence after it.
//
// Drawn by the runtime's painter (WindowPainter, game-ui.md D8) over the whole
// window, from the pictures in the player's assets/splash, both made from the
// logo (assets/logo/ghost-engine-logo-white.svg): splash-lines.png, a row a
// line, how thick each is along it, and splash-name.png, the lettering as
// distances from its outline, so both are sharp at any size; the face of the
// line said under a long load, Gabarito Bold, copied there from the
// editor's fonts when the player is built; and splash-sound.wav. Main thread
// only.
//
// The studio's card is the project's: its manifest's "studioSplash", a logo
// (a PNG of the project's, drawn in its own colours at its own aspect) on a
// background colour, which takes the engine's card's place at once when that
// has played, and stays until the game's first frame (PlayerMain). Where it
// names a sound, that plays once as the card comes or as long after as it
// says, on the same bus, and rings out into the load; an intro skipped before
// it plays none. Where it has pictures the logo moves through (StudioCard's
// frames), they are shown first, sixty a second, and the logo takes their
// place: it alone is what stands, and what a skip shows.
class PlayerSplash
{
public:
    // The studio's card, as the project's manifest says it. Every path is an
    // absolute one.
    struct StudioCard
    {
        // One picture of the logo's movement, a PNG of the logo's own size,
        // and the sixtieth of a second of the card it comes in at. It stays
        // until the next one comes, and the last gives way to the logo.
        struct Frame
        {
            int number = 0;
            std::string path;
        };

        std::string logoPath;
        glm::vec4 background = glm::vec4(0.0f, 0.0f, 0.0f, 1.0f);
        // A clip's (AudioService::LoadClip), empty for a card without one,
        // and the seconds it waits once the card has come.
        std::string soundPath;
        float soundDelay = 0.0f;
        // By their numbers, the lowest first; none for a logo that stands.
        std::vector<Frame> frames;
    };

    // Frees the sounds once they have finished playing, and the pictures and
    // the face at once: it is let go on the main thread, with the window's GL
    // context current.
    ~PlayerSplash();

    // Before Begin: the studio's card, played after the engine's.
    void UseStudioCard(const StudioCard& card);

    // Once, before the window is shown: its sounds, the engine's card's
    // pictures and the painter's program are made ready, so that the window
    // comes with the first frame in it.
    void Begin();

    // Once a frame, before Draw: how far the animation moves, and each card's
    // sound played as the card comes. Nothing moves before the first Draw, so
    // the sound and the lines begin together. A step is held to a frame's worth
    // while a card moves, so a slow frame does not skip the person's coming or
    // the studio's logo's; what stands after stands as long as it says, however
    // few frames that is.
    void Advance(float seconds);

    // A key or a click during the intro: it ends now, the studio's card
    // shown whole where there is one, and the game loads.
    void Skip();

    // Whether what is left of the intro stands still: the engine's card has
    // played, and the studio's logo stands. A frame may be held then with
    // nothing to see of it.
    bool IsStill() const;

    // Whether the intro has played, so the game may be loaded behind it.
    bool IsIntroOver() const;

    // Over the whole window, `windowWidth` by `windowHeight` points on
    // `framebufferWidth` by `framebufferHeight` pixels.
    void Draw(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight);

    // Once, as the intro ends and the game is about to be read: the dots
    // DrawLoading's card has at its foot are given to the system to turn,
    // over `systemWindow` (LoadingDots).
    void BeginLoading(void* systemWindow, int windowWidth, int windowHeight, int framebufferHeight);

    // The last card held while the game is read behind it, `seconds` since
    // the intro ended: three dots at the foot of the window that take turns
    // to brighten, coming in once the wait is long enough to be one, and over
    // them `note` while it is not empty, a line of why the wait is long. The
    // dots are the system's to turn, whatever the main thread waits for, and
    // drawn here only where it does not (LoadingDots).
    void DrawLoading(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight, float seconds,
                     const std::string& note, float noteShare);

private:
    // The engine's card and the studio's after it, in seconds.
    float IntroLength() const;
    // How long the studio's logo moves once its card has come, in seconds; 0
    // for one that stands from the first.
    float StudioMotionLength() const;
    // The next of the studio card's pictures not read yet, the logo first;
    // false when there is none left. One a frame while the engine's logo
    // stands, so that none is waited for once the card has come.
    bool ReadNextStudioPicture();
    // What the studio's card shows now: a picture of its movement, or the logo.
    const TextureLoader::Texture& StudioPictureNow();
    void ReadEngineCardPictures();
    // Where the loading dots stand, in pixels, and the points to a unit of
    // the card's foot, which the line over them is laid by too.
    static float LoadingUnit(int windowWidth, int windowHeight);
    static LoadingDots::Layout DotsLayout(int windowWidth, int windowHeight, int framebufferHeight);
    // What is written on the card held: white on a dark one, black on a light.
    glm::vec3 LoadingInk() const;
    // `pixelsPerPoint` framebuffer pixels to a point: the logo's lines are
    // laid on whole pixels.
    void DrawEngineCard(float windowWidth, float windowHeight, float pixelsPerPoint);
    void DrawStudioCard(float windowWidth, float windowHeight);

    float introTime = 0.0f;

    bool hasStudioCard = false;
    StudioCard studioCard;
    // Read once, while the engine's logo stands or on the studio card's first
    // frame; a logo that would not read stays invalid and leaves the card its
    // colour alone.
    bool hasReadStudioLogo = false;
    TextureLoader::Texture studioLogo;
    // The logo's movement, a picture for each of the card's frames, read as
    // the logo is; one that would not read is the logo's own.
    std::vector<TextureLoader::Texture> studioPictures;

    WindowPainter painter;
    bool hasEngineCardAssets = false;
    // Whether a frame of it has been drawn: its clock begins there.
    bool hasDrawn = false;
    TextureLoader::Texture linesImage;
    TextureLoader::Texture nameImage;
    LoadingDots loadingDots;
    // The face of the line under a long load, the painter's handle; -1 until
    // one is said, and when it would not read, and the line is left out.
    int noteFont = -1;
    // The engine's card's sound, AudioService's ClipId, -1, its InvalidClip,
    // until Begin; and whether it has been played, or passed over by a skip.
    int soundClip = -1;
    bool isSoundDone = false;
    // The studio card's own sound, and whether it has been played or passed
    // over; the clip stays invalid where the card names none.
    int studioSoundClip = -1;
    bool isStudioSoundDone = false;
};
