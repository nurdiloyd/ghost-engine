#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>

#include <functional>
#include <vector>

// Where a game's 3D pass is drawn: a multisampled framebuffer the size of the
// viewport, which GameHost owns, binds before the game draws and copies into the
// window once the game and the editor's overlay are done with it.
//
// It exists for three reasons. Every game is anti-aliased at once, without the
// window itself being multisampled — the editor's GUI draws into the window
// and has no use for it. A resolve and any later post-process have somewhere to live.
// And no game can leak state into the window's frame: a renderer that sets the
// viewport to the whole window, as SceneRenderer once did at the end of its
// pass, is setting it on a framebuffer it is not drawing the frame into.
//
// The colour is cleared OPAQUE, to whatever the caller draws behind the
// viewport, rather than to transparent and composited with alpha. A game that
// blends with glBlendFunc(SRC_ALPHA, ONE_MINUS_SRC_ALPHA) writes that same
// factor into the alpha channel too, so a translucent road marking over an
// opaque sky leaves alpha below one — and a composite that believed it would
// let the panel show through every marking. Blending over the background colour
// inside the target is the same arithmetic as blending over the panel was.
//
// MAIN THREAD ONLY, like every other GL call. Built on the first Begin, rebuilt
// when the size changes, released by Release().
class GameRenderTarget
{
public:
    // Bind the target at this size, rebuilding it if the size changed, and clear
    // its colour to `clearColor` and its depth to the far plane. Leaves the
    // viewport and the scissor on the whole target, depth test on. False when
    // the target could not be built, in which case nothing is bound.
    bool Begin(int width, int height, const glm::vec4& clearColor);

    // Resolve the samples and copy the result into the framebuffer that was
    // bound when Begin was called, into the rectangle at the given pixel of
    // the given size: pixel for pixel when it is the target's, made smaller
    // with linear filtering, and made larger (a render scale, sands-engine.md
    // E10, or an editor's Game view higher than its 1080 pixels) by an
    // upscale that keeps edges and sharpens by QualitySettings::sharpness
    // (graphics-quality.md M2). That framebuffer is bound again afterwards.
    void Present(int destinationX, int destinationY, int destinationWidth, int destinationHeight);

    // The last presented image, as the game drew it — none of the editor's
    // cards or the HUD over it, which are drawn into the window afterwards —
    // in RGB rows from the bottom up (GL's order). False before the first
    // Present. Leaves the read framebuffer as it found it.
    bool ReadPresented(std::vector<unsigned char>& outRgb, int& outWidth, int& outHeight) const;

    // Give the GL objects back. Called while the context is still current.
    void Release();

    // The single-sampled framebuffer the samples were resolved into, which
    // holds the last presented picture until the next Begin, and its size.
    GLuint ResolvedFramebuffer() const { return resolveFramebuffer; }
    // The multisampled one, whose depth (GL_DEPTH_COMPONENT32F) stays until
    // the next Begin: what a player's frame interpolation reads (M7b).
    GLuint MultisampleFramebuffer() const { return multisampleFramebuffer; }
    // The last presented picture copied again into the bound draw
    // framebuffer, with its bottom-left corner at the given pixel.
    void CopyResolved(int destinationX, int destinationY) const;
    // `draw` run with the presented picture bound to draw into, at its own
    // size, and the framebuffer bound before put back: what is drawn over the
    // picture after Present (a UI layer drawn apart, graphics-quality.md M2)
    // reaches what reads it back.
    void DrawIntoResolved(const std::function<void()>& draw);
    int Width() const { return targetWidth; }
    int Height() const { return targetHeight; }

private:
    bool Build(int width, int height);
    // The upscale drawn into the bound draw framebuffer's rectangle; false,
    // and nothing drawn, when its program could not be made.
    bool DrawUpscaled(int destinationX, int destinationY, int destinationWidth, int destinationHeight);

    int targetWidth = 0;
    int targetHeight = 0;
    int sampleCount = 0;
    // What the quality asked for when it was built, so a change rebuilds it.
    int requestedSamples = 0;

    GLuint multisampleFramebuffer = 0;
    GLuint multisampleColor = 0;
    GLuint multisampleDepth = 0;

    // Single-sampled: a multisampled framebuffer can only be blitted into one of
    // exactly its own format, which the window's is not promised to be, so the
    // samples are resolved here first and this is what is copied out.
    GLuint resolveFramebuffer = 0;
    // A texture, so the upscale can read it.
    GLuint resolveColor = 0;

    // The upscale's program and the empty vertex array its triangle is drawn
    // with; made on the first upscale, and tried once.
    GLuint upscaleProgram = 0;
    GLuint upscaleVertexArray = 0;
    bool hasUpscaleFailed = false;

    // What Begin found bound — the window's — which Present hands back.
    GLint previousFramebuffer = 0;
};
