#include "PlayerSplash.h"

#include "Contexts/Contexts.h"
#include "Infrastructure/Audio/AudioService.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace
{
    // Relative to the player's Resources, where it runs (Constants).
    const std::string LinesPath = "ghost-engine-source/assets/splash/splash-lines.png";
    const std::string NamePath = "ghost-engine-source/assets/splash/splash-name.png";
    // Made for it: one soft mallet hit (B4), played three times (Hits), and
    // the same hit left to ring for 2 s, for the ones that should not die at
    // once.
    const std::string SoundPath = "ghost-engine-source/assets/splash/splash-sound.wav";
    const std::string LongSoundPath = "ghost-engine-source/assets/splash/splash-sound-long.wav";
    // The face of the line said under a long load. The editor's own, which
    // the player's build copies beside the splash's pictures.
    const std::string NoteFontPath = "ghost-engine-source/assets/splash/Gabarito-Bold.ttf";

    const glm::vec4 BackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
    const glm::vec4 LogoColor(1.0f, 1.0f, 1.0f, 1.0f);

    // The timeline, in seconds from the start of the intro: the thin lines
    // and the name are there from its first frame. The lowest line begins to
    // swell first and the topmost SwellRise later, each for SwellLength, so
    // the person comes up through them.
    const float SwellStart = 0.45f;
    const float SwellRise = 0.45f;
    const float SwellLength = 0.88f;
    const float EngineCardLength = 2.2f;
    // The studio's card, cut to after it, logo and all, then held.
    const float StudioCardLength = 2.4f;

    // The sound's hits, rising through E major: one as the person is half
    // there, then two together as the last line has swollen. A pitch is the
    // note's over the clip's B4. The first and the last ring on; the middle
    // one, under the last, is short.
    struct Hit
    {
        float time;
        float pitch;
        float volume;
        bool isLong;
    };
    const Hit Hits[] = {
        {1.15f, 1.0f, 0.7f, true},                                                  // B4
        {SwellStart + SwellRise + SwellLength - 0.09f, 1.33484f, 0.82f, false},     // E5
        {SwellStart + SwellRise + SwellLength, 1.68181f, 1.0f, true},               // G#5
    };
    const int HitCount = (int)(sizeof(Hits) / sizeof(Hits[0]));

    const float LongestStep = 1.0f / 30.0f;
    // A wait shorter than this after the intro shows no dots.
    const float LoadingDotsAfter = 0.8f;

    // The logo, as shares of its lines' length: from one line's middle to the
    // next's, and from the first line's upper edge to the name's top and to its
    // foot. A line's thicknesses are shares of that step from line to line.
    const int LineCount = 34;
    const float LineStep = 0.028303f;
    const float NameTop = 1.01426f;
    const float NameHeight = 0.04908f;
    const float ThinLine = 0.13565f;
    const float ThickLine = 0.71045f;
    // The name's picture: 1024 pixels of name across, and round it a few of
    // what lies outside its outline.
    const float NamePicturePixels = 1024.0f;
    const float NamePicturePadding = 4.0f;

    float Progress(float time, float start, float length)
    {
        return std::clamp((time - start) / length, 0.0f, 1.0f);
    }

    // From 0 to 1 with neither a start nor a stop to be seen.
    float Eased(float progress)
    {
        return progress * progress * progress * (progress * (progress * 6.0f - 15.0f) + 10.0f);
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
    // On the intro's own clock, so a hit lands with what a slow frame held.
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
        DrawEngineCard((float)windowWidth, (float)windowHeight,
                       (float)framebufferHeight / (float)std::max(windowHeight, 1));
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
        DrawEngineCard(width, height, static_cast<float>(framebufferHeight) / std::max(height, 1.0f));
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
        if (noteFont < 0)
        {
            noteFont = painter.LoadFont(NoteFontPath);
        }
        const float size = 19.0f * unit;
        const float textWidth = painter.TextWidth(noteFont, note, size);
        painter.DrawTextLine(noteFont, note, 0.5f * (width - textWidth), dotsY - 26.0f * unit, size,
                             glm::vec4(ink, 0.62f * noteShare));
    }
    painter.End();
}

void PlayerSplash::DrawEngineCard(float windowWidth, float windowHeight, float pixelsPerPoint)
{
    if (!hasEngineCardAssets)
    {
        linesImage = painter.LoadPicture(LinesPath);
        nameImage = painter.LoadPicture(NamePath);
        hasEngineCardAssets = true;
    }

    painter.FillRect(0.0f, 0.0f, windowWidth, windowHeight, BackgroundColor);

    // The lines' length, from the window's shorter side, and the step from
    // one to the next then made whole pixels, with every line's middle in the
    // middle of one, so that all of them are as thin and as sharp.
    const float pixels = std::max(pixelsPerPoint, 0.01f);
    const float wanted = std::clamp(std::min(windowWidth, windowHeight) * 0.36f, 150.0f, 380.0f);
    const float step = std::max(std::round(wanted * LineStep * pixels), 3.0f) / pixels;
    const float length = step / LineStep;
    // The whole of it, the name's foot its lowest, centred on the window.
    const float left = std::round((windowWidth - length) / 2.0f * pixels) / pixels;
    const float top = (windowHeight - length * (NameTop + NameHeight)) / 2.0f;
    const float firstMiddle = (std::floor((top + step * ThinLine / 2.0f) * pixels) + 0.5f) / pixels;

    const float thin = step * ThinLine;
    for (int line = 0; line < LineCount; line++)
    {
        const float fromBottom = 1.0f - static_cast<float>(line) / static_cast<float>(LineCount - 1);
        const float swell = Eased(Progress(introTime, SwellStart + SwellRise * fromBottom, SwellLength));
        const float thick = thin + (step * ThickLine - thin) * swell;
        painter.DrawSwellingLine(linesImage, line, left, firstMiddle + step * static_cast<float>(line), length, thin,
                                 thick, LogoColor);
    }

    // The name, as long as the lines.
    const float namePixel = length / NamePicturePixels;
    const float nameY = firstMiddle - thin / 2.0f + length * NameTop;
    painter.DrawOutline(nameImage, left - NamePicturePadding * namePixel, nameY - NamePicturePadding * namePixel,
                        static_cast<float>(nameImage.width) * namePixel,
                        static_cast<float>(nameImage.height) * namePixel, LogoColor);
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
