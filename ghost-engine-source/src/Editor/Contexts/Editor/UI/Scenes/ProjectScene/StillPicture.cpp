#include "Contexts/Editor/UI/Scenes/ProjectScene/StillPicture.h"

#include <glad/glad.h>

#include <cstdlib>
#include <cstring>

namespace
{
    // The longest a kept picture stands in for the game's.
    constexpr double kLongestShownSeconds = 0.25;

    // GHOST_STILL_PICTURE=off draws the game with every frame, to compare.
    bool IsTurnedOff()
    {
        static const bool isOff = []()
        {
            const char* setting = std::getenv("GHOST_STILL_PICTURE");
            return setting != nullptr && std::strcmp(setting, "off") == 0;
        }();
        return isOff;
    }

    void CopyColor(GLuint from, int fromX, int fromY, GLuint to, int toX, int toY, int width, int height)
    {
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, from);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, to);
        glBlitFramebuffer(fromX, fromY, fromX + width, fromY + height, toX, toY, toX + width, toY + height,
                          GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
}

bool StillPicture::IsOf(const Look& look) const
{
    return isKept && keptLook.game == look.game && keptLook.objectsVersion == look.objectsVersion &&
           keptLook.view == look.view && keptLook.gizmoMode == look.gizmoMode && keptLook.x == look.x &&
           keptLook.y == look.y && keptLook.width == look.width && keptLook.height == look.height &&
           keptLook.cameraEye == look.cameraEye && keptLook.cameraFocus == look.cameraFocus &&
           keptLook.cameraUp == look.cameraUp && keptLook.background == look.background &&
           keptLook.selection == look.selection;
}

void StillPicture::Keep(const Look& look)
{
    isKept = false;
    if (IsTurnedOff() || look.width <= 0 || look.height <= 0)
    {
        return;
    }
    GLint windowFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &windowFramebuffer);
    if (texture == 0 || textureWidth != look.width || textureHeight != look.height)
    {
        GLint samples = 0;
        glGetIntegerv(GL_SAMPLES, &samples);
        if (samples > 0)
        {
            return;
        }
        GLint boundTexture = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundTexture);
        if (texture == 0)
        {
            glGenTextures(1, &texture);
            glGenFramebuffers(1, &framebuffer);
        }
        glBindTexture(GL_TEXTURE_2D, texture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, look.width, look.height, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(boundTexture));
        glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture, 0);
        bool isComplete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(windowFramebuffer));
        if (!isComplete)
        {
            Release();
            return;
        }
        textureWidth = look.width;
        textureHeight = look.height;
    }
    CopyColor(static_cast<GLuint>(windowFramebuffer), look.x, look.y, framebuffer, 0, 0, look.width, look.height);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(windowFramebuffer));
    keptLook = look;
    keptAt = std::chrono::steady_clock::now();
    isKept = true;
}

bool StillPicture::Show(const Look& look)
{
    if (!IsOf(look) ||
        std::chrono::duration<double>(std::chrono::steady_clock::now() - keptAt).count() > kLongestShownSeconds)
    {
        return false;
    }
    GLint windowFramebuffer = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &windowFramebuffer);
    CopyColor(framebuffer, 0, 0, static_cast<GLuint>(windowFramebuffer), look.x, look.y, look.width, look.height);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(windowFramebuffer));
    glDisable(GL_DEPTH_TEST);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glUseProgram(0);
    return true;
}

void StillPicture::Release()
{
    if (framebuffer != 0)
    {
        glDeleteFramebuffers(1, &framebuffer);
        framebuffer = 0;
    }
    if (texture != 0)
    {
        glDeleteTextures(1, &texture);
        texture = 0;
    }
    textureWidth = 0;
    textureHeight = 0;
    isKept = false;
}
