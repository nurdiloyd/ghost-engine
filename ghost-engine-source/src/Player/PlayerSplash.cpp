#include "PlayerSplash.h"

#include "Contexts/Contexts.h"
#include "Infrastructure/Audio/AudioService.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace
{
    // Relative to the player's Resources, where it runs (Constants).
    const std::string GhostPath = "ghost-engine-source/assets/splash/splash-ghost.png";
    const std::string DotPath = "ghost-engine-source/assets/splash/splash-dot.png";
    // Made for it: one soft mallet hit (B4), played three times (Hits), and
    // the same hit left to ring for 2 s, for the ones that should not die at
    // once.
    const std::string SoundPath = "ghost-engine-source/assets/splash/splash-sound.wav";
    const std::string LongSoundPath = "ghost-engine-source/assets/splash/splash-sound-long.wav";
    // The name's face: bold, beside the round ghost. The editor's own, which
    // the player's build copies beside the splash's pictures.
    const std::string NameFontPath = "ghost-engine-source/assets/splash/Gabarito-Bold.ttf";

    const glm::vec4 BackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
    const glm::vec4 NameColor(1.0f, 1.0f, 1.0f, 1.0f);
    const glm::vec4 GhostColor(1.0f, 1.0f, 1.0f, 1.0f);

    // The timeline, in seconds from the start of the intro: everything is
    // there from its first frame, and the ghost blinks once.
    const float BlinkStart = 1.6f;
    const float BlinkLength = 0.18f;
    const float EngineCardLength = 2.2f;
    // The studio's card, cut to after it, logo and all, then held.
    const float StudioCardLength = 2.4f;

    // The sound's hits, rising through E major: one once the ghost has been
    // there a moment, then two at the blink, as the eyes are shut and as they are
    // open again. A pitch is the note's over the clip's B4. The first and
    // the last ring on; the middle one, under the last, is short.
    struct Hit
    {
        float time;
        float pitch;
        float volume;
        bool isLong;
    };
    const Hit Hits[] = {
        {1.15f, 1.0f, 0.7f, true},                                   // B4
        {BlinkStart + BlinkLength / 2.0f, 1.33484f, 0.82f, false},   // E5
        {BlinkStart + BlinkLength, 1.68181f, 1.0f, true},            // G#5
    };
    const int HitCount = (int)(sizeof(Hits) / sizeof(Hits[0]));

    const float LongestStep = 1.0f / 30.0f;
    // A wait shorter than this after the intro shows no dots.
    const float LoadingDotsAfter = 0.8f;

    // The ghost's picture, in its own pixels: 525 by 629, cut from the
    // 1024-pixel icon at (227, 190). The icon's centre, which the ghost is
    // placed around as the icon places it, is (285, 322) in it, and its eyes
    // are 64 by 69, centred on (274.3, 202.2) and (407.2, 202.3).
    const float GhostWidth = 525.0f;
    const float GhostHeight = 629.0f;
    const float IconCentreX = 285.0f;
    const float EyeWidth = 64.0f;
    const float EyeHeight = 69.0f;
    const float LeftEyeX = 274.3f;
    const float RightEyeX = 407.2f;
    const float EyeY = 202.25f;

    float Progress(float time, float start, float length)
    {
        return std::clamp((time - start) / length, 0.0f, 1.0f);
    }
}

PlayerSplash::~PlayerSplash()
{
    // Not cut off: the clip is freed once nothing plays it, which may be
    // after the game is in.
    AudioService* audioService = Contexts::Get<AudioService>();
    audioService->ReleaseClip(soundClip);
    audioService->ReleaseClip(longSoundClip);
    audioService->ReleaseClip(studioSoundClip);
    painter.Release();
}

void PlayerSplash::UseStudioCard(const std::string& logoPath, glm::vec4 background, const std::string& soundPath)
{
    hasStudioCard = true;
    studioLogoPath = logoPath;
    studioBackground = background;
    studioSoundPath = soundPath;
}

void PlayerSplash::Begin()
{
    AudioService* audioService = Contexts::Get<AudioService>();
    soundClip = audioService->LoadClip(SoundPath);
    longSoundClip = audioService->LoadClip(LongSoundPath);
    if (!studioSoundPath.empty())
    {
        studioSoundClip = audioService->LoadClip(studioSoundPath);
    }
}

void PlayerSplash::Advance(float seconds)
{
    introTime = std::min(introTime + (IsStill() ? seconds : std::min(seconds, LongestStep)), IntroLength());
    // On the intro's own clock, so a hit lands with the blink a slow frame held.
    while (hitsPlayed < HitCount && introTime >= Hits[hitsPlayed].time)
    {
        const Hit& hit = Hits[hitsPlayed];
        Contexts::Get<AudioService>()->Play(hit.isLong ? longSoundClip : soundClip, AudioBus::Interface, hit.volume,
                                            hit.pitch);
        hitsPlayed++;
    }
    if (hasStudioCard && !isStudioSoundDone && introTime >= EngineCardLength)
    {
        Contexts::Get<AudioService>()->Play(studioSoundClip, AudioBus::Interface, 1.0f);
        isStudioSoundDone = true;
    }
}

void PlayerSplash::Skip()
{
    introTime = IntroLength();
    // A skipped intro plays none of the sounds it had not reached.
    hitsPlayed = HitCount;
    isStudioSoundDone = true;
}

bool PlayerSplash::IsStill() const
{
    return introTime >= EngineCardLength;
}

bool PlayerSplash::IsIntroOver() const
{
    return introTime >= IntroLength();
}

float PlayerSplash::IntroLength() const
{
    return hasStudioCard ? EngineCardLength + StudioCardLength : EngineCardLength;
}

void PlayerSplash::Draw(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight)
{
    painter.Begin(windowWidth, windowHeight, framebufferWidth, framebufferHeight);
    if (hasStudioCard && introTime >= EngineCardLength)
    {
        DrawStudioCard((float)windowWidth, (float)windowHeight);
    }
    else
    {
        DrawEngineCard((float)windowWidth, (float)windowHeight);
    }
    painter.End();
}

void PlayerSplash::DrawLoading(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight,
                               float seconds, const std::string& note, float noteShare)
{
    const float width = static_cast<float>(windowWidth);
    const float height = static_cast<float>(windowHeight);
    painter.Begin(windowWidth, windowHeight, framebufferWidth, framebufferHeight);
    if (hasStudioCard)
    {
        DrawStudioCard(width, height);
    }
    else
    {
        DrawEngineCard(width, height);
    }
    // In white on a dark card, in black on a light one.
    const glm::vec4 ground = hasStudioCard ? studioBackground : BackgroundColor;
    const float lightness = 0.2126f * ground.r + 0.7152f * ground.g + 0.0722f * ground.b;
    const glm::vec3 ink = (lightness > 0.5f) ? glm::vec3(0.0f) : glm::vec3(1.0f);
    const float shorter = std::min(width, height);
    const float unit = std::clamp(shorter / 900.0f, 0.6f, 2.0f);
    const float appear = std::clamp((seconds - LoadingDotsAfter) / 0.4f, 0.0f, 1.0f);
    const float dotsY = height - 64.0f * unit;
    const float radius = 4.0f * unit;
    for (int dot = 0; dot < 3 && appear > 0.0f; dot++)
    {
        const float turn = 0.5f + 0.5f * std::sin(6.2831853f * (seconds * 0.8f - static_cast<float>(dot) / 5.0f));
        const float x = 0.5f * width + static_cast<float>(dot - 1) * 18.0f * unit;
        painter.FillRect(x - radius, dotsY - radius, 2.0f * radius, 2.0f * radius,
                         glm::vec4(ink, appear * (0.18f + 0.5f * turn)), radius);
    }
    if (!note.empty() && noteShare > 0.0f)
    {
        if (nameFont < 0)
        {
            nameFont = painter.LoadFont(NameFontPath);
        }
        const float size = 19.0f * unit;
        const float textWidth = painter.TextWidth(nameFont, note, size);
        painter.DrawTextLine(nameFont, note, 0.5f * (width - textWidth), dotsY - 26.0f * unit, size,
                             glm::vec4(ink, 0.62f * noteShare));
    }
    painter.End();
}

void PlayerSplash::DrawEngineCard(float windowWidth, float windowHeight)
{
    if (!hasEngineCardAssets)
    {
        ghostImage = painter.LoadPicture(GhostPath);
        dotImage = painter.LoadPicture(DotPath);
        nameFont = painter.LoadFont(NameFontPath);
        hasEngineCardAssets = true;
    }

    painter.FillRect(0.0f, 0.0f, windowWidth, windowHeight, BackgroundColor);

    // The ghost's height, from the window's shorter side, and the
    // whole of it — the ghost and the name under it — centred on the window.
    float size = std::clamp(std::min(windowWidth, windowHeight) * 0.3f, 112.0f, 260.0f);
    float centreX = windowWidth / 2.0f;
    float ghostTop = windowHeight / 2.0f - size * 0.66f;
    float centreY = ghostTop + size / 2.0f;

    float unit = size / GhostHeight;
    float ghostX = centreX - IconCentreX * unit;
    float ghostY = centreY - GhostHeight / 2.0f * unit;
    painter.DrawTemplate(ghostImage, ghostX, ghostY, GhostWidth * unit, GhostHeight * unit, GhostColor);

    // The blink: the eyes close to a tenth of their height and open again.
    float blink = 1.0f - std::sin(Progress(introTime, BlinkStart, BlinkLength) * 3.14159265f) * 0.9f;
    float eyeWidth = EyeWidth * unit;
    float eyeHeight = EyeHeight * blink * unit;
    for (float eyeX : {LeftEyeX, RightEyeX})
    {
        float eyeCentreX = ghostX + eyeX * unit;
        float eyeCentreY = ghostY + EyeY * unit;
        painter.DrawTemplate(dotImage, eyeCentreX - eyeWidth / 2.0f, eyeCentreY - eyeHeight / 2.0f, eyeWidth,
                             eyeHeight, BackgroundColor);
    }

    // The name, centred under the ghost, its ascent to its descent 0.17 of the
    // ghost's height.
    const std::string name = "Ghost Engine";
    float ghostBottom = ghostTop + size;
    float nameSize = size * 0.17f;
    float nameWidth = painter.TextWidth(nameFont, name, nameSize);
    painter.DrawTextLine(nameFont, name, centreX - nameWidth / 2.0f, ghostBottom + size * 0.32f, nameSize, NameColor);
}

void PlayerSplash::DrawStudioCard(float windowWidth, float windowHeight)
{
    if (!hasReadStudioLogo)
    {
        studioLogo = painter.LoadPicture(studioLogoPath);
        hasReadStudioLogo = true;
    }

    painter.FillRect(0.0f, 0.0f, windowWidth, windowHeight, studioBackground);
    if (!studioLogo.IsValid() || studioLogo.width <= 0 || studioLogo.height <= 0)
    {
        return;
    }

    // The logo fits a box from the window's shorter side, at its own aspect,
    // centred on the window.
    float box = std::clamp(std::min(windowWidth, windowHeight) * 0.3f, 120.0f, 340.0f);
    float unit = box / (float)std::max(studioLogo.width, studioLogo.height);
    float logoWidth = (float)studioLogo.width * unit;
    float logoHeight = (float)studioLogo.height * unit;
    painter.DrawPicture(studioLogo, (windowWidth - logoWidth) / 2.0f, (windowHeight - logoHeight) / 2.0f, logoWidth,
                        logoHeight);
}
