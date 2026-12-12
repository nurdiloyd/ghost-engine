#include "Contexts/Game/DepthRange.h"

#include "Contexts/Game/RasterDebug.h"

#include <glm/gtc/matrix_transform.hpp>

namespace
{
    // Whether the picture's way is set now, which UseStandard undoes.
    bool g_isPictureSet = false;

    bool HasClipControl()
    {
#ifdef __APPLE__
        return false;
#else
        // The vendored loader is GL 3.3's with 4.x as extensions
        // (graphics-quality.md D2): a 4.5 context sets ARB_clip_control.
        return GLAD_GL_ARB_clip_control && glad_glClipControl != nullptr;
#endif
    }
}

namespace DepthRange
{
    bool IsReversed()
    {
        return HasClipControl() && RasterDebug().reversedDepth;
    }

    glm::mat4 Perspective(float verticalFov, float aspect, float nearPlane, float farPlane)
    {
        if (!IsReversed())
        {
            return glm::perspective(verticalFov, aspect, nearPlane, farPlane);
        }
        // glm's zero-to-one projection with the planes given the other way
        // round: the near plane at 1 and the far at 0.
        return glm::perspectiveRH_ZO(verticalFov, aspect, farPlane, nearPlane);
    }

    void UsePicture()
    {
        if (!IsReversed())
        {
            g_isPictureSet = false;
            return;
        }
        glClipControl(GL_LOWER_LEFT, GL_ZERO_TO_ONE);
        glDepthFunc(GL_GREATER);
        glClearDepth(0.0);
        g_isPictureSet = true;
    }

    void UseStandard()
    {
        if (!g_isPictureSet && !HasClipControl())
        {
            return;
        }
        if (HasClipControl())
        {
            glClipControl(GL_LOWER_LEFT, GL_NEGATIVE_ONE_TO_ONE);
        }
        glDepthFunc(GL_LESS);
        glClearDepth(1.0);
        g_isPictureSet = false;
    }

    GLenum Nearer()
    {
        return IsReversed() ? GL_GREATER : GL_LESS;
    }

    GLenum NearerOrEqual()
    {
        return IsReversed() ? GL_GEQUAL : GL_LEQUAL;
    }

    GLenum Farther()
    {
        return IsReversed() ? GL_LESS : GL_GREATER;
    }

    GLenum FartherOrEqual()
    {
        return IsReversed() ? GL_LEQUAL : GL_GEQUAL;
    }

    float OffsetSign()
    {
        return IsReversed() ? -1.0f : 1.0f;
    }

    float EmptyDepth()
    {
        return IsReversed() ? 0.0f : 1.0f;
    }

    void SetUniforms(GLuint program)
    {
        glUniform1f(glGetUniformLocation(program, "u_depthScale"), IsReversed() ? 1.0f : 2.0f);
        glUniform1f(glGetUniformLocation(program, "u_depthEmpty"), EmptyDepth());
    }
}
