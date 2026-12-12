#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>

// Where a SceneRenderer keeps a frame's LIGHT until its last pass
// (graphics-quality.md M1).
//
// The game's target is eight bits a channel, and a colour written there is a
// colour for the screen: until this, every program ended in the tone curve,
// so what is seen through, the dust and the ambient occlusion were mixed in
// encoded colour, and bloom took what the screen had already clipped. Now the
// programs that light the world write linear, pre-exposed light into a
// half-float colour of this target's own, and one last pass
// (SceneRenderer::DrawPost) takes it through the curve into the game's.
//
// It is the HOST's target with another colour in front of it. The host's
// framebuffer (GameHost's GameRenderTarget: a multisampled RGBA8 colour and a
// depth) is bound when a renderer starts; this makes a framebuffer of
//
//   colour 0  the light: a multisampled RGBA16F texture of its own, its
//             alpha how much of a sample is covered (0 where nothing is
//             drawn, so the host's background shows there);
//   colour 1  the host's own colour, as the DISPLAY LAYER: what is authored
//             in screen colours and stands in the world (a SpriteRenderer, a
//             TextRenderer), premultiplied, its alpha what it covers;
//   depth     the host's own depth,
//
// so nothing is copied, a sprite is depth-tested and anti-aliased against the
// world as before, and after the last pass the host's target holds the
// finished picture and its depth, for the UI layer and the editor's outlines
// to be drawn over as they always were.
//
// What is drawn where is chosen by the draw buffers: the light alone (the
// sky, everything opaque, the passes over it); the light and the layer
// (what is seen through and lit: it is blended into the light, and takes its
// share off the layer behind it, so a pane or a puff of dust in front of a
// sign dims the sign); the layer alone (a sprite, a text).
//
// MAIN THREAD ONLY, with the context current.
class LightTarget
{
public:
    ~LightTarget();

    // With the host's framebuffer bound and cleared: makes the light's
    // framebuffer over it (again when the host's size or samples changed),
    // binds it, clears the light and the layer, and leaves the light alone
    // to be drawn into. False, with the host's framebuffer still bound, when
    // the host's is not one this can stand on (no framebuffer object, or
    // attachments that are not renderbuffers): the frame is then drawn as
    // light into eight bits, dark, and the log says why, once.
    bool Begin(int width, int height);

    bool IsOn() const { return isOn; }

    // The three ways to draw into it (above). Each sets the draw buffers and
    // the blend functions that go with it; blending itself is the caller's
    // to turn on.
    void UseLightAlone() const;
    void UseLightAndLayer() const;
    void UseLayerAlone() const;

    // The host's framebuffer bound again, for the last pass and what follows.
    void BindHost() const;

    GLuint Framebuffer() const { return framebuffer; }
    GLuint LightTexture() const { return lightTexture; }
    int Samples() const { return samples; }

    // What the host cleared its target to: the colour of the screen wherever
    // the frame draws nothing.
    const glm::vec3& Background() const { return background; }
    void SetBackground(const glm::vec3& color) { background = color; }

    void Release();

private:
    GLuint framebuffer = 0;
    GLuint lightTexture = 0;
    GLint hostFramebuffer = 0;
    int width = 0;
    int height = 0;
    int samples = 0;
    bool isOn = false;
    bool hasSaidWhyNot = false;
    glm::vec3 background = glm::vec3(0.0f);
};
