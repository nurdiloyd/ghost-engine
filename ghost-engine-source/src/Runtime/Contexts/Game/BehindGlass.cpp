#include "Contexts/Game/BehindGlass.h"

#include <algorithm>

namespace
{
    // A half-float picture and the framebuffer it is written through. False
    // when the GL will not have it.
    bool MakePicture(int width, int height, bool hasMips, GLuint& outTexture, GLuint& outFramebuffer)
    {
        glGenTextures(1, &outTexture);
        glBindTexture(GL_TEXTURE_2D, outTexture);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, width, height, 0, GL_RGBA, GL_HALF_FLOAT, nullptr);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, hasMips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glGenFramebuffers(1, &outFramebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, outFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, outTexture, 0);
        return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
}

BehindGlass::~BehindGlass()
{
    Release();
}

bool BehindGlass::Take(GLuint framebuffer, int targetWidth, int targetHeight, const Region& region, bool hasMips)
{
    // On even pixels, so a pixel of the half-size copy is four of the target's.
    const int fromX = std::clamp(region.fromX, 0, targetWidth) / 2 * 2;
    const int fromY = std::clamp(region.fromY, 0, targetHeight) / 2 * 2;
    const int toX = std::min((std::clamp(region.toX, 0, targetWidth) + 1) / 2 * 2, targetWidth / 2 * 2);
    const int toY = std::min((std::clamp(region.toY, 0, targetHeight) + 1) / 2 * 2, targetHeight / 2 * 2);
    if (fromX >= toX || fromY >= toY)
    {
        return false;
    }
    GLint drawFramebuffer = 0;
    GLint readFramebuffer = 0;
    GLint boundTexture = 0;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &boundTexture);
    const int halfWidth = std::max(targetWidth / 2, 1);
    const int halfHeight = std::max(targetHeight / 2, 1);
    bool isMade = true;
    if (width != targetWidth || height != targetHeight)
    {
        Release();
        isMade = MakePicture(targetWidth, targetHeight, false, resolvedTexture, resolvedFramebuffer) &&
                 MakePicture(halfWidth, halfHeight, true, halfTexture, halfFramebuffer);
        if (isMade)
        {
            width = targetWidth;
            height = targetHeight;
        }
        else
        {
            Release();
        }
    }
    if (isMade)
    {
        // A scissor would cut the copies short.
        const GLboolean wasScissoring = glIsEnabled(GL_SCISSOR_TEST);
        glDisable(GL_SCISSOR_TEST);
        // The samples first, which are resolved only at their own size.
        glBindFramebuffer(GL_READ_FRAMEBUFFER, framebuffer);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, resolvedFramebuffer);
        glBlitFramebuffer(fromX, fromY, toX, toY, fromX, fromY, toX, toY, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, resolvedFramebuffer);
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, halfFramebuffer);
        glBlitFramebuffer(fromX, fromY, toX, toY, fromX / 2, fromY / 2, toX / 2, toY / 2, GL_COLOR_BUFFER_BIT,
                          GL_LINEAR);
        if (hasMips)
        {
            glBindTexture(GL_TEXTURE_2D, halfTexture);
            glGenerateMipmap(GL_TEXTURE_2D);
        }
        if (wasScissoring)
        {
            glEnable(GL_SCISSOR_TEST);
        }
    }
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(boundTexture));
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
    glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
    return isMade;
}

void BehindGlass::Release()
{
    for (GLuint* framebuffer : {&resolvedFramebuffer, &halfFramebuffer})
    {
        if (*framebuffer != 0)
        {
            glDeleteFramebuffers(1, framebuffer);
            *framebuffer = 0;
        }
    }
    for (GLuint* texture : {&resolvedTexture, &halfTexture})
    {
        if (*texture != 0)
        {
            glDeleteTextures(1, texture);
            *texture = 0;
        }
    }
    width = 0;
    height = 0;
}
