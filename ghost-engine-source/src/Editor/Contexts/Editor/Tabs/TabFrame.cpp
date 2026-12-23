#include "Contexts/Editor/Tabs/TabFrame.h"

#include "Contexts/Services/LogService.h"
#include "Contexts/Services/WindowService.h"

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#include <algorithm>

TabFrame::~TabFrame()
{
    End();
}

bool TabFrame::Begin(long processId, const std::string& token, void* window, std::string& outError)
{
    End();
    std::string reason;
    if (!SharedSurface::IsAvailable(reason))
    {
        outError = reason;
        return false;
    }
    if (!link.Create(TabLink::NameFor(processId, token)))
    {
        outError = "the memory a tab shares with the shell could not be made";
        return false;
    }
    glfwWindow = window;
    isMirror = false;
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(static_cast<GLFWwindow*>(glfwWindow), &width, &height);
    if (!MakeFrame(std::max(width, 1), std::max(height, 1), outError))
    {
        End();
        return false;
    }
    isBegun = true;
    return true;
}

bool TabFrame::BeginMirror(void* window, std::string& outError)
{
    End();
    glfwWindow = window;
    isMirror = true;
    int width = 0;
    int height = 0;
    glfwGetFramebufferSize(static_cast<GLFWwindow*>(glfwWindow), &width, &height);
    if (!MakeFrame(std::max(width, 1), std::max(height, 1), outError))
    {
        End();
        return false;
    }
    isBegun = true;
    return true;
}

void TabFrame::End()
{
    if (isBegun || framebuffer != 0)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    ReleaseFrame();
    producer.Release();
    link.Close();
    isBegun = false;
    hasShell = false;
    window = TabWindowState();
}

bool TabFrame::MakeFrame(int width, int height, std::string& outError)
{
    ReleaseFrame();
    GLint boundTexture = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundTexture);
    GLint boundRenderbuffer = 0;
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &boundRenderbuffer);

    glGenTextures(1, &colorTexture);
    glBindTexture(GL_TEXTURE_2D, colorTexture);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    // Depth and stencil as a window's own framebuffer has them.
    glGenRenderbuffers(1, &depthStencil);
    glBindRenderbuffer(GL_RENDERBUFFER, depthStencil);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    glGenFramebuffers(1, &framebuffer);
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, colorTexture, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER, depthStencil);
    bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(boundTexture));
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(boundRenderbuffer));
    if (!isComplete)
    {
        outError = "a framebuffer of " + std::to_string(width) + " x " + std::to_string(height) +
                   " could not be made for the frame";
        ReleaseFrame();
        return false;
    }
    frameWidth = width;
    frameHeight = height;
    // A frame nothing has drawn yet is black, not whatever the memory held.
    GLboolean wasScissorEnabled = glIsEnabled(GL_SCISSOR_TEST);
    glDisable(GL_SCISSOR_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);
    if (wasScissorEnabled == GL_TRUE)
    {
        glEnable(GL_SCISSOR_TEST);
    }
    if (!isMirror && !producer.Resize(width, height, outError))
    {
        ReleaseFrame();
        return false;
    }
    return true;
}

void TabFrame::ReleaseFrame()
{
    if (framebuffer != 0)
    {
        glDeleteFramebuffers(1, &framebuffer);
        framebuffer = 0;
    }
    if (colorTexture != 0)
    {
        glDeleteTextures(1, &colorTexture);
        colorTexture = 0;
    }
    if (depthStencil != 0)
    {
        glDeleteRenderbuffers(1, &depthStencil);
        depthStencil = 0;
    }
    frameWidth = 0;
    frameHeight = 0;
}

void TabFrame::ReadLink()
{
    TabWindowState read;
    if (link.ReadWindow(read))
    {
        // The window changed under the user's hand (the pointer, a button,
        // its size, focus, which tab is in front): what sets this tab's pace
        // (WindowService::NoteUserInput). The heartbeat alone is no change.
        bool isChanged = !hasShell || read.pointWidth != window.pointWidth || read.pointHeight != window.pointHeight ||
                         read.pixelWidth != window.pixelWidth || read.pixelHeight != window.pixelHeight ||
                         read.contentScale != window.contentScale || read.isFront != window.isFront ||
                         read.isFocused != window.isFocused || read.isMinimized != window.isMinimized ||
                         read.buttons != window.buttons;
        bool hasPointerMoved = read.pointerX != window.pointerX || read.pointerY != window.pointerY;
        window = read;
        hasShell = true;
        if (isChanged || hasPointerMoved)
        {
            WindowService::NoteUserInput(isChanged ? WindowService::Touch::LinkWindow
                                                   : WindowService::Touch::LinkPointer);
        }
    }
}

bool TabFrame::GetWindowSize(int* width, int* height) const
{
    if (isMirror || !hasShell || window.pointWidth <= 0 || window.pointHeight <= 0)
    {
        return false;
    }
    *width = window.pointWidth;
    *height = window.pointHeight;
    return true;
}

bool TabFrame::GetFramebufferSize(int* width, int* height) const
{
    if (frameWidth <= 0 || frameHeight <= 0)
    {
        return false;
    }
    *width = frameWidth;
    *height = frameHeight;
    return true;
}

bool TabFrame::GetContentScale(float* scale) const
{
    if (isMirror || !hasShell || window.contentScale <= 0.0f)
    {
        return false;
    }
    *scale = window.contentScale;
    return true;
}

bool TabFrame::GetCursorPos(double* x, double* y) const
{
    if (isMirror)
    {
        return false;
    }
    // A tab behind has no pointer: it is parked off the window.
    bool hasPointer = hasShell && window.isFront;
    // In the frame a button changes, where the pointer was when it did: a
    // click lands where it was made, whatever the pointer did since.
    *x = hasPointer ? (hasPressPlace ? pressX : window.pointerX) : -1.0;
    *y = hasPointer ? (hasPressPlace ? pressY : window.pointerY) : -1.0;
    return true;
}

bool TabFrame::IsMouseButtonDown(int button, bool* isDown) const
{
    if (isMirror)
    {
        return false;
    }
    *isDown = hasShell && window.isFront && (buttons & (1 << button)) != 0;
    return true;
}

bool TabFrame::IsWindowFocused(bool* isFocused) const
{
    if (isMirror)
    {
        return false;
    }
    *isFocused = hasShell && window.isFront && window.isFocused;
    return true;
}

bool TabFrame::IsWindowMinimized(bool* isMinimized) const
{
    if (isMirror)
    {
        return false;
    }
    *isMinimized = hasShell && window.isMinimized;
    return true;
}

bool TabFrame::SetCursorCaptured(bool isCaptured)
{
    if (isMirror)
    {
        return false;
    }
    link.AskPointerCapture(isCaptured);
    return true;
}

bool TabFrame::TakeEvent(Event& outEvent)
{
    if (isMirror)
    {
        return false;
    }
    TabLinkBlock::Event linked;
    while (true)
    {
        if (!link.PeekEvent(linked))
        {
            return false;
        }
        if (linked.type != 3)
        {
            link.AdvanceEvent();
            break;
        }
        // A button: taken here, not handed on. One change to a button a
        // frame; a second waits for the next, and everything after it with
        // it, so the order holds.
        int button = std::min(std::max(linked.key, 0), 2);
        if (hasButtonChanged[button])
        {
            return false;
        }
        hasButtonChanged[button] = true;
        buttons = linked.action != 0 ? (buttons | (1 << button)) : (buttons & ~(1 << button));
        hasPressPlace = true;
        pressX = linked.x;
        pressY = linked.y;
        link.AdvanceEvent();
        WindowService::NoteUserInput(WindowService::Touch::LinkEvent);
    }
    outEvent.type = linked.type == 1 ? Event::Type::Character : (linked.type == 2 ? Event::Type::Scroll : Event::Type::Key);
    outEvent.key = linked.key;
    outEvent.scancode = linked.scancode;
    outEvent.action = linked.action;
    outEvent.modifiers = linked.modifiers;
    outEvent.codepoint = linked.codepoint;
    outEvent.x = linked.x;
    outEvent.y = linked.y;
    return true;
}

void TabFrame::BindFrame()
{
    if (framebuffer != 0)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    }
}

void TabFrame::PresentFrame()
{
    if (!isBegun)
    {
        return;
    }
    if (isMirror)
    {
        // To the process's own window, which the bridge swaps next.
        GLboolean wasScissorEnabled = glIsEnabled(GL_SCISSOR_TEST);
        glDisable(GL_SCISSOR_TEST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
        glBlitFramebuffer(0, 0, frameWidth, frameHeight, 0, 0, frameWidth, frameHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        if (wasScissorEnabled == GL_TRUE)
        {
            glEnable(GL_SCISSOR_TEST);
        }
    }
    else if (window.isFront || isWanted || framesPublished == 0)
    {
        // A tab behind draws for itself alone (its agent's screenshots), and
        // hands nothing over; its first frame is published whichever it is,
        // so the shell has a picture of it the moment it is chosen.
        int latest = producer.Publish(framebuffer);
        if (latest >= 0)
        {
            framesPublished++;
            TabFrameState state;
            state.generation = producer.Generation();
            state.width = producer.Width();
            state.height = producer.Height();
            state.latest = latest;
            state.frameCounter = framesPublished;
            for (int index = 0; index < SharedSurface::kTextureCount; index++)
            {
                state.textureHandles[index] = producer.Handle(index);
            }
            link.WriteFrame(state);
            // The shell may be asleep between frames: it draws this one now.
            link.WakeOtherSide();
        }
    }

    if (!isMirror)
    {
        // The frame is over: the events of the next are taken after the swap.
        hasButtonChanged[0] = false;
        hasButtonChanged[1] = false;
        hasButtonChanged[2] = false;
        hasPressPlace = false;
    }
    FollowWindow();
}

void TabFrame::FollowWindow()
{
    if (!isBegun)
    {
        return;
    }
    // The window as the next frame is to know it, and the frame's size with it.
    int wantedWidth = frameWidth;
    int wantedHeight = frameHeight;
    if (isMirror)
    {
        glfwGetFramebufferSize(static_cast<GLFWwindow*>(glfwWindow), &wantedWidth, &wantedHeight);
    }
    else
    {
        ReadLink();
        if (!window.isFront)
        {
            buttons = 0;
        }
        if (hasShell && window.pixelWidth > 0 && window.pixelHeight > 0)
        {
            wantedWidth = window.pixelWidth;
            wantedHeight = window.pixelHeight;
        }
    }
    if (wantedWidth > 0 && wantedHeight > 0 && (wantedWidth != frameWidth || wantedHeight != frameHeight))
    {
        std::string error;
        if (!MakeFrame(wantedWidth, wantedHeight, error) && !hasLoggedFailure)
        {
            hasLoggedFailure = true;
            LogService::Log("[Tabs] The frame could not be made at the window's size: " + error + ".");
        }
    }
}
