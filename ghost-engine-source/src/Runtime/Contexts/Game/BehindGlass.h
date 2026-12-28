#pragma once
#include <glad/glad.h>

// WHAT STANDS BEHIND FROSTED GLASS: the frame's light as it is so far, the
// opaque world and whatever see-through was drawn before, kept in a picture
// of its own whose mips are its blur. A see-through part rough past what a
// pane is (a misty tube, frosted plastic) reads what is behind it here,
// spread as far as it is rough, in place of being blended over it sharp.
//
// Taken for each such part as it is drawn, only where it stands on the screen,
// and never in a frame that has none: a resolve of the light's samples there, a
// copy of that at half the size and, where the blur is wide, its mips.
//
// MAIN THREAD ONLY, with the context current.
class BehindGlass
{
public:
    ~BehindGlass();

    // The pixels of the target one is taken from, from the first up to and not
    // with the last.
    struct Region
    {
        int fromX = 0;
        int fromY = 0;
        int toX = 0;
        int toY = 0;
    };

    // Takes what `framebuffer`, `width` by `height` pixels, holds in its first
    // colour in `region`, its mips too when `hasMips`, and leaves the
    // framebuffers bound as they were. What it held outside the region is what
    // it was. False, and nothing to read, where the GL will not make the
    // pictures.
    bool Take(GLuint framebuffer, int width, int height, const Region& region, bool hasMips);

    // The half-size picture, with mips, read linearly and held at its edges.
    GLuint Texture() const { return halfTexture; }

    void Release();

private:
    GLuint resolvedTexture = 0;
    GLuint resolvedFramebuffer = 0;
    GLuint halfTexture = 0;
    GLuint halfFramebuffer = 0;
    int width = 0;
    int height = 0;
};
