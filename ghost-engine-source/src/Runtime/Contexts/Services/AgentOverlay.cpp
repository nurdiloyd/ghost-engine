#include "Contexts/Services/AgentOverlay.h"

#include "Contexts/Contexts.h"
#include "Contexts/Services/AgentServer.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Bridges/IGLBridge.h"
#include "Infrastructure/Bridges/NativeWindow.h"
#include "Infrastructure/Constants.h"
#include "Infrastructure/Time.h"

#include <algorithm>
#include <cmath>

namespace
{
    // How fast the dot closes on the pointer: exponential, so the same at any
    // frame rate.
    const float DotFollowRate = 20.0f;

    // How far in from the window's edges the glow reaches, in points.
    const float GlowWidth = 16.0f;
}

void AgentOverlay::UseColors(const Colors& newColors)
{
    colors = newColors;
}

void AgentOverlay::Advance(bool isAtWork)
{
    if (isAtWork)
    {
        activityTime += Time::DeltaTime();
        activityFade = std::min(activityFade + Time::DeltaTime() * 3.0f, 1.0f);
    }
    else
    {
        activityFade = std::max(activityFade - Time::DeltaTime() * 3.0f, 0.0f);
        if (activityFade <= 0.0f)
        {
            activityTime = 0.0f;
        }
    }

    AgentServer* agentServer = Contexts::Get<AgentServer>();
    if (!agentServer->IsLocked() || !agentServer->remoteInputActive.load())
    {
        isTrailing = false;
        return;
    }
    float pointerX = (float)agentServer->remoteMouseX.load();
    float pointerY = (float)agentServer->remoteMouseY.load();
    if (!isTrailing)
    {
        dotX = pointerX;
        dotY = pointerY;
        isTrailing = true;
    }
    float dotStep = 1.0f - std::exp(-DotFollowRate * Time::DeltaTime());
    dotX += (pointerX - dotX) * dotStep;
    dotY += (pointerY - dotY) * dotStep;
}

void AgentOverlay::BeginPainting()
{
    IGLBridge* bridge = Contexts::Get<WindowService>()->GetBridge();
    int windowWidth = 0;
    int windowHeight = 0;
    int framebufferWidth = 0;
    int framebufferHeight = 0;
    bridge->GetWindowSize(&windowWidth, &windowHeight);
    bridge->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
    painter.Begin(windowWidth, windowHeight, framebufferWidth, framebufferHeight);
}

void AgentOverlay::DrawGlow()
{
    if (activityFade <= 0.0f)
    {
        return;
    }

    WindowService* windowService = Contexts::Get<WindowService>();
    int windowWidth = 0;
    int windowHeight = 0;
    windowService->GetBridge()->GetWindowSize(&windowWidth, &windowHeight);
    float cornerRadius = NativeWindow::CornerRadius(static_cast<GLFWwindow*>(windowService->GetNativeWindow()));

    glm::vec4 glowColor = colors.sign;
    glowColor.a = activityFade * (0.45f + 0.2f * std::sin(activityTime * 2.5f));
    BeginPainting();
    painter.InnerGlow(0.0f, 0.0f, (float)windowWidth, (float)windowHeight, glowColor, GlowWidth, cornerRadius);
    painter.End();
}

void AgentOverlay::DrawCursor()
{
    if (!isTrailing)
    {
        return;
    }

    if (!hasCursorImages)
    {
        cursorImage = painter.LoadPicture(Constants::IconAgentCursor);
        shadowImage = painter.LoadPicture(Constants::IconAgentCursorShadow);
        hasCursorImages = true;
    }

    AgentServer* agentServer = Contexts::Get<AgentServer>();
    bool isPressed = agentServer->remoteMouseLeft.load() || agentServer->remoteMouseRight.load() ||
                     agentServer->remoteMouseMiddle.load();
    float cursorSize = isPressed ? 6.5f : 8.0f;
    float shadowOffsetX = isPressed ? 0.0f : 5.0f;
    float shadowOffsetY = isPressed ? 0.0f : 5.0f;
    // The shadow image is the 48-pixel disc blurred on a 76-pixel canvas, so
    // the canvas is drawn that much larger than the disc it holds.
    const float shadowCanvasPerDisc = 76.0f / 48.0f;
    float shadowDiscSize = cursorSize + 2.0f;
    float shadowCanvasSize = shadowDiscSize * shadowCanvasPerDisc;
    float pointerX = (float)agentServer->remoteMouseX.load();
    float pointerY = (float)agentServer->remoteMouseY.load();

    BeginPainting();
    float shadowX = dotX + shadowOffsetX;
    float shadowY = dotY + shadowOffsetY;
    painter.DrawTemplate(shadowImage, shadowX - shadowCanvasSize / 2.0f, shadowY - shadowCanvasSize / 2.0f,
                         shadowCanvasSize, shadowCanvasSize, colors.pointerShadow, true);

    // A small white centre, scaled with the dot so it shrinks with it on a
    // press (2 points on the 8-point dot at rest), and always exactly on the
    // pointer. Between the shadow and the dot: the dot covers it once it has
    // caught up, and it shows only while the dot trails a move.
    float centreSize = cursorSize * (2.0f / 8.0f);
    painter.DrawTemplate(cursorImage, pointerX - centreSize / 2.0f, pointerY - centreSize / 2.0f, centreSize,
                         centreSize, colors.pointerCentre, true);

    painter.DrawTemplate(cursorImage, dotX - cursorSize / 2.0f, dotY - cursorSize / 2.0f, cursorSize, cursorSize,
                         colors.sign, true);
    painter.End();
}

void AgentOverlay::Release()
{
    painter.Release();
    hasCursorImages = false;
    cursorImage = TextureLoader::Texture();
    shadowImage = TextureLoader::Texture();
}
