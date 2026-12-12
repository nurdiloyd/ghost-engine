#include "Contexts/Game/LightTarget.h"

#include "Contexts/Services/LogService.h"

#include <string>

namespace
{
    // A renderbuffer attached to the framebuffer bound for drawing: its
    // name, or 0 when that attachment is not a renderbuffer.
    GLuint AttachedRenderbuffer(GLenum attachment)
    {
        GLint objectType = GL_NONE;
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_TYPE,
                                              &objectType);
        if (objectType != GL_RENDERBUFFER)
        {
            return 0;
        }
        GLint objectName = 0;
        glGetFramebufferAttachmentParameteriv(GL_DRAW_FRAMEBUFFER, attachment, GL_FRAMEBUFFER_ATTACHMENT_OBJECT_NAME,
                                              &objectName);
        return static_cast<GLuint>(objectName);
    }
}

LightTarget::~LightTarget()
{
    Release();
}

bool LightTarget::Begin(int targetWidth, int targetHeight)
{
    isOn = false;
    glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &hostFramebuffer);

    // What the host cleared to: the screen's colour where nothing is drawn.
    GLfloat cleared[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    glGetFloatv(GL_COLOR_CLEAR_VALUE, cleared);
    background = glm::vec3(cleared[0], cleared[1], cleared[2]);

    GLuint hostColor = (hostFramebuffer != 0) ? AttachedRenderbuffer(GL_COLOR_ATTACHMENT0) : 0;
    GLuint hostDepth = (hostFramebuffer != 0) ? AttachedRenderbuffer(GL_DEPTH_ATTACHMENT) : 0;
    // Drawing two colours at once and blending each its own way is OpenGL
    // 4.0's, which glad holds as its extension.
    if (hostColor == 0 || hostDepth == 0 || GLAD_GL_ARB_draw_buffers_blend == 0)
    {
        if (!hasSaidWhyNot)
        {
            hasSaidWhyNot = true;
            LogService::Error("[LightTarget] The game's target is not one the frame's light can be kept over (a "
                              "framebuffer of renderbuffers, on a driver with ARB_draw_buffers_blend): the frame is "
                              "drawn without its last pass.");
        }
        return false;
    }

    GLint boundRenderbuffer = 0;
    GLint hostSamples = 0;
    glGetIntegerv(GL_RENDERBUFFER_BINDING, &boundRenderbuffer);
    glBindRenderbuffer(GL_RENDERBUFFER, hostColor);
    glGetRenderbufferParameteriv(GL_RENDERBUFFER, GL_RENDERBUFFER_SAMPLES, &hostSamples);
    glBindRenderbuffer(GL_RENDERBUFFER, static_cast<GLuint>(boundRenderbuffer));

    if (lightTexture == 0 || width != targetWidth || height != targetHeight || samples != hostSamples)
    {
        Release();
        width = targetWidth;
        height = targetHeight;
        samples = hostSamples;
        GLint boundTexture = 0;
        glGetIntegerv(GL_TEXTURE_BINDING_2D_MULTISAMPLE, &boundTexture);
        glGenTextures(1, &lightTexture);
        glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, lightTexture);
        // Fixed sample places, as a renderbuffer's are: the host's colour and
        // depth are attached beside it.
        // Half floats with an alpha: R11F_G11F_B10F, half the size, was tried
        // and bought nothing that could be measured at 3840x2161
        // (graphics-quality.md M1), and has no alpha for what covers a sample.
        glTexImage2DMultisample(GL_TEXTURE_2D_MULTISAMPLE, samples, GL_RGBA16F, width, height, GL_TRUE);
        glBindTexture(GL_TEXTURE_2D_MULTISAMPLE, static_cast<GLuint>(boundTexture));
        glGenFramebuffers(1, &framebuffer);
    }

    // Attached again every frame: the host makes its renderbuffers anew when
    // its size changes, and a new one may be given an old one's name.
    glBindFramebuffer(GL_FRAMEBUFFER, framebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D_MULTISAMPLE, lightTexture, 0);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_RENDERBUFFER, hostColor);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, hostDepth);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE)
    {
        glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(hostFramebuffer));
        if (!hasSaidWhyNot)
        {
            hasSaidWhyNot = true;
            LogService::Error("[LightTarget] The light's framebuffer is incomplete at " + std::to_string(width) + "x" +
                              std::to_string(height) + ", " + std::to_string(samples) +
                              " samples: the frame is drawn without its last pass.");
        }
        return false;
    }

    // No light and nothing covered, and an empty layer; the depth is the
    // host's, cleared by it.
    const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    const GLfloat nothing[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    glDrawBuffers(2, both);
    glClearBufferfv(GL_COLOR, 0, nothing);
    glClearBufferfv(GL_COLOR, 1, nothing);
    isOn = true;
    UseLightAlone();
    return true;
}

void LightTarget::UseLightAlone() const
{
    if (!isOn)
    {
        return;
    }
    const GLenum light = GL_COLOR_ATTACHMENT0;
    glDrawBuffers(1, &light);
    // The alpha is what a sample is covered by, so it is summed as cover is:
    // what is drawn over it, and what that leaves of what was there.
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

void LightTarget::UseLightAndLayer() const
{
    if (!isOn)
    {
        return;
    }
    const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, both);
    glBlendFuncSeparateiARB(0, GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    // The layer behind it keeps what this lets through.
    glBlendFuncSeparateiARB(1, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE_MINUS_SRC_ALPHA);
}

void LightTarget::UseLayerAlone() const
{
    if (!isOn)
    {
        return;
    }
    const GLenum layer = GL_COLOR_ATTACHMENT1;
    glDrawBuffers(1, &layer);
    // Premultiplied as it is laid down, so the last pass can put the lit
    // picture under it.
    glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
}

void LightTarget::BindHost() const
{
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(hostFramebuffer));
}

void LightTarget::Release()
{
    if (framebuffer != 0)
    {
        glDeleteFramebuffers(1, &framebuffer);
    }
    if (lightTexture != 0)
    {
        glDeleteTextures(1, &lightTexture);
    }
    framebuffer = 0;
    lightTexture = 0;
    width = 0;
    height = 0;
    samples = 0;
    isOn = false;
}
