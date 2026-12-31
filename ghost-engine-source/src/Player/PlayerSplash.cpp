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
    // Made for it: a low, shaking weight (E and F, their octaves, a little
    // dust) that comes down for a third of a second, stops dead at 0.35 s and
    // leaves a short room behind it.
    const std::string SoundPath = "ghost-engine-source/assets/splash/splash-sound.wav";
    // The face of the line said under a long load. The editor's own, which
    // the player's build copies beside the splash's pictures.
    const std::string NoteFontPath = "ghost-engine-source/assets/splash/Gabarito-Bold.ttf";

    const glm::vec4 BackgroundColor(0.0f, 0.0f, 0.0f, 1.0f);
    const glm::vec4 LogoColor(1.0f, 1.0f, 1.0f, 1.0f);

    // The timeline, in seconds from the intro's first frame on screen, which
    // is also when the sound begins: the thin lines and the name are there
    // from that frame. The lowest line begins to swell first and the topmost
    // SwellRise later, each for SwellLength, so the person comes up through
    // them and is whole at 0.55 s. The sound runs ahead of them, as the user
    // chose by ear: it stops while the last lines still grow, and the logo
    // then stands in silence.
    const float SwellStart = 0.04f;
    const float SwellRise = 0.17f;
    const float SwellLength = 0.34f;
    const float EngineCardLength = 1.4f;
    // The studio's card, cut to after it, logo and all, then held: at least
    // this long, its logo's movement included.
    const float StudioCardLength = 2.4f;
    // The pictures of a studio's logo that moves, a second.
    const float StudioFrameRate = 60.0f;

    const float LongestStep = 1.0f / 30.0f;
    // The dots under a long load, in units of the card's foot
    // (PlayerSplash::LoadingUnit): their middles above the window's lower
    // edge, from one to the next, and a dot's radius.
    const float DotsAboveFoot = 64.0f;
    const float DotsSpacing = 18.0f;
    const float DotsRadius = 4.0f;

    // The logo, as shares of its lines' length: from one line's middle to the
    // next's, and from the first line's upper edge to the name's top and to its
    // foot. A line's thicknesses are shares of that step from line to line.
    const int LineCount = 34;
    const float LineStep = 0.028303f;
    const float NameTop = 1.01426f;
    const float NameHeight = 0.04908f;
    const float ThinLine = 0.13565f;
    const float ThickLine = 0.71045f;
    // The name's picture: 1024 pixels of name across, round it a few of what
    // lies outside its outline, and how much its value grows a pixel inwards.
    const float NamePicturePixels = 1024.0f;
    const float NamePicturePadding = 4.0f;
    const float NamePictureDistance = 21.0f / 255.0f;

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
    audioService->ReleaseClip(studioSoundClip);
    painter.Release();
}

void PlayerSplash::UseStudioCard(const StudioCard& card)
{
    hasStudioCard = true;
    studioCard = card;
}

void PlayerSplash::Begin()
{
    AudioService* audioService = Contexts::Get<AudioService>();
    soundClip = audioService->LoadClip(SoundPath);
    if (!studioCard.soundPath.empty())
    {
        studioSoundClip = audioService->LoadClip(studioCard.soundPath);
    }
    painter.Prepare();
    ReadEngineCardPictures();
}

void PlayerSplash::Advance(float seconds)
{
    // The window is shown and sized just before the first frame, which makes
    // it a long one: the clock and the sound wait until it is on screen, or
    // the sound would run ahead.
    if (!hasDrawn)
    {
        return;
    }
    if (!isSoundDone)
    {
        Contexts::Get<AudioService>()->Play(soundClip, AudioBus::Interface, 1.0f);
        isSoundDone = true;
    }
    introTime = std::min(introTime + (IsStill() ? seconds : std::min(seconds, LongestStep)), IntroLength());
    if (hasStudioCard && !isStudioSoundDone && introTime >= EngineCardLength + studioCard.soundDelay)
    {
        Contexts::Get<AudioService>()->Play(studioSoundClip, AudioBus::Interface, 1.0f);
        isStudioSoundDone = true;
    }
}

void PlayerSplash::Skip()
{
    introTime = IntroLength();
    // A skipped intro plays none of the sounds it had not reached.
    isSoundDone = true;
    isStudioSoundDone = true;
}

bool PlayerSplash::IsStill() const
{
    return introTime >= EngineCardLength + StudioMotionLength();
}

bool PlayerSplash::IsIntroOver() const
{
    return introTime >= IntroLength();
}

float PlayerSplash::IntroLength() const
{
    return hasStudioCard ? EngineCardLength + std::max(StudioCardLength, StudioMotionLength()) : EngineCardLength;
}

float PlayerSplash::StudioMotionLength() const
{
    if (!hasStudioCard || studioCard.frames.empty())
    {
        return 0.0f;
    }
    // The last picture has its own sixtieth of a second, then the logo.
    return static_cast<float>(studioCard.frames.back().number + 1) / StudioFrameRate;
}

bool PlayerSplash::ReadNextStudioPicture()
{
    if (!hasReadStudioLogo)
    {
        studioLogo = painter.LoadPicture(studioCard.logoPath);
        hasReadStudioLogo = true;
        return true;
    }
    if (studioPictures.size() < studioCard.frames.size())
    {
        studioPictures.push_back(painter.LoadPicture(studioCard.frames[studioPictures.size()].path));
        return true;
    }
    return false;
}

const TextureLoader::Texture& PlayerSplash::StudioPictureNow()
{
    if (!hasReadStudioLogo)
    {
        ReadNextStudioPicture();
    }
    const float cardTime = introTime - EngineCardLength;
    if (cardTime >= StudioMotionLength())
    {
        return studioLogo;
    }
    // How many of the pictures have come in; before the first, the logo.
    size_t come = 0;
    while (come < studioCard.frames.size() &&
           static_cast<float>(studioCard.frames[come].number) <= cardTime * StudioFrameRate + 0.01f)
    {
        ++come;
    }
    while (studioPictures.size() < come && ReadNextStudioPicture())
    {
    }
    return (come > 0 && studioPictures[come - 1].IsValid()) ? studioPictures[come - 1] : studioLogo;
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
        if (hasStudioCard && introTime >= SwellStart + SwellRise + SwellLength)
        {
            ReadNextStudioPicture();
        }
    }
    painter.End();
    hasDrawn = true;
}

void PlayerSplash::BeginLoading(void* systemWindow, int windowWidth, int windowHeight, int framebufferHeight)
{
    loadingDots.Show(systemWindow, LoadingInk(), DotsLayout(windowWidth, windowHeight, framebufferHeight));
}

float PlayerSplash::LoadingUnit(int windowWidth, int windowHeight)
{
    return std::clamp(static_cast<float>(std::min(windowWidth, windowHeight)) / 900.0f, 0.6f, 2.0f);
}

LoadingDots::Layout PlayerSplash::DotsLayout(int windowWidth, int windowHeight, int framebufferHeight)
{
    const float unit = LoadingUnit(windowWidth, windowHeight);
    const float pixelsPerPoint =
        static_cast<float>(framebufferHeight) / std::max(static_cast<float>(windowHeight), 1.0f);
    LoadingDots::Layout layout;
    layout.middle = glm::vec2(0.5f * static_cast<float>(windowWidth),
                              static_cast<float>(windowHeight) - DotsAboveFoot * unit) * pixelsPerPoint;
    layout.spacing = DotsSpacing * unit * pixelsPerPoint;
    layout.radius = DotsRadius * unit * pixelsPerPoint;
    return layout;
}

glm::vec3 PlayerSplash::LoadingInk() const
{
    const glm::vec4 ground = hasStudioCard ? studioCard.background : BackgroundColor;
    const float lightness = 0.2126f * ground.r + 0.7152f * ground.g + 0.0722f * ground.b;
    return (lightness > 0.5f) ? glm::vec3(0.0f) : glm::vec3(1.0f);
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
    const glm::vec3 ink = LoadingInk();
    const float unit = LoadingUnit(windowWidth, windowHeight);
    const float dotsY = height - DotsAboveFoot * unit;
    if (loadingDots.IsShown())
    {
        loadingDots.Place(DotsLayout(windowWidth, windowHeight, framebufferHeight));
    }
    else
    {
        const float appear =
            std::clamp((seconds - LoadingDots::AppearAfterSeconds) / LoadingDots::AppearSeconds, 0.0f, 1.0f);
        const float radius = DotsRadius * unit;
        for (int dot = 0; dot < LoadingDots::Count && appear > 0.0f; dot++)
        {
            const float turns = seconds * LoadingDots::TurnsPerSecond - static_cast<float>(dot) * LoadingDots::TurnBetweenDots;
            const float turn = 0.5f + 0.5f * std::sin(6.2831853f * turns);
            const float x = 0.5f * width + static_cast<float>(dot - LoadingDots::Count / 2) * DotsSpacing * unit;
            painter.FillRect(x - radius, dotsY - radius, 2.0f * radius, 2.0f * radius,
                             glm::vec4(ink, appear * (LoadingDots::FaintestShare + LoadingDots::TurningShare * turn)),
                             radius);
        }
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

void PlayerSplash::ReadEngineCardPictures()
{
    if (hasEngineCardAssets)
    {
        return;
    }
    linesImage = painter.LoadPicture(LinesPath);
    nameImage = painter.LoadPicture(NamePath);
    hasEngineCardAssets = true;
}

void PlayerSplash::DrawEngineCard(float windowWidth, float windowHeight, float pixelsPerPoint)
{
    ReadEngineCardPictures();

    painter.FillRect(0.0f, 0.0f, windowWidth, windowHeight, BackgroundColor);

    // The lines' length, from the window's shorter side, and the step from
    // one to the next then made whole pixels, with every line's middle in the
    // middle of one, so that all of them are as thin and as sharp.
    const float pixels = std::max(pixelsPerPoint, 0.01f);
    const float wanted = std::clamp(std::min(windowWidth, windowHeight) * 0.18f, 75.0f, 190.0f);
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

    // The name, as long as the lines, its top on a whole pixel.
    const float namePixel = length / NamePicturePixels;
    const float nameY = std::round((firstMiddle - thin / 2.0f + length * NameTop) * pixels) / pixels;
    painter.DrawOutline(nameImage, NamePictureDistance, left - NamePicturePadding * namePixel,
                        nameY - NamePicturePadding * namePixel, static_cast<float>(nameImage.width) * namePixel,
                        static_cast<float>(nameImage.height) * namePixel, LogoColor);
}

void PlayerSplash::DrawStudioCard(float windowWidth, float windowHeight)
{
    const TextureLoader::Texture& picture = StudioPictureNow();
    painter.FillRect(0.0f, 0.0f, windowWidth, windowHeight, studioCard.background);
    if (!studioLogo.IsValid() || studioLogo.width <= 0 || studioLogo.height <= 0)
    {
        return;
    }

    // The logo fits a box from the window's shorter side, at its own aspect,
    // centred on the window.
    float box = std::clamp(std::min(windowWidth, windowHeight) * 0.27f, 108.0f, 306.0f);
    float unit = box / (float)std::max(studioLogo.width, studioLogo.height);
    float logoWidth = (float)studioLogo.width * unit;
    float logoHeight = (float)studioLogo.height * unit;
    painter.DrawPicture(picture, (windowWidth - logoWidth) / 2.0f, (windowHeight - logoHeight) / 2.0f, logoWidth,
                        logoHeight);
}
