#pragma once

#include "Infrastructure/TextureLoader.h"

#include <glad/glad.h>
#include <glm/glm.hpp>

#include <memory>
#include <string>
#include <vector>

// What an application draws over its whole window that is neither its game
// nor the editor's GUI (game-ui.md D8): a player's opening (PlayerSplash) and
// the glow and pointer an agent's driving lights (AgentOverlay), which the
// editor draws too, and the frame round what is being recorded
// (ScreenRecorder, screen-recording.md M5). The editor's GUI is the editor's alone (game-ui.md D1):
// the runtime and a player link none, and draw these with this instead.
//
// In window points from the window's top-left, y down, as the pointer is
// given. A rectangle has round corners, and the inner glow falls off by the
// distances the editor's GUI measures its own with, so the glow looks as it
// did when that drew it;
// a picture is a template in a colour or its own colours; text is GhostText's,
// a line of it sized by its height, its glyphs' distances read as the world's
// text reads them (SceneRenderer).
//
// It is the application's chrome, and never in the SDK (copy-project-sdk.cmake):
// a game draws its screens as objects in front of its camera.
//
// MAIN THREAD ONLY, with the window's GL context current. Release frees what
// it made on the GPU; the destructor does not, since an owner that outlives
// the window (a player's global) would free into a context that is gone.
class WindowPainter
{
public:
    WindowPainter();
    ~WindowPainter();
    WindowPainter(const WindowPainter&) = delete;
    WindowPainter& operator=(const WindowPainter&) = delete;

    // Its program linked now rather than by its first drawing, for a window
    // whose first frame is to follow at once.
    void Prepare();

    // A drawing over the default framebuffer's whole window, `windowWidth` by
    // `windowHeight` points on `framebufferWidth` by `framebufferHeight`
    // pixels: the viewport set to the whole of it, no scissor, no depth test,
    // blended over what is there. End puts the blend off and the depth test
    // back on, as the editor's GUI frame leaves them.
    void Begin(int windowWidth, int windowHeight, int framebufferWidth, int framebufferHeight);
    void End();

    // A rectangle in a colour, its corners rounded by `cornerRadius` points
    // (round ones, no more than half its shorter side), its edges a pixel soft.
    void FillRect(float x, float y, float width, float height, const glm::vec4& color, float cornerRadius = 0.0f);

    // A colour at the inside of a rectangle's edge fading inwards over
    // `glowWidth` points: strongest at the edge, falling off with the square
    // of the depth, its contours measured from corners at least 1.5 times the
    // glow's width round so no crease runs in from a corner; the edge itself
    // follows `cornerRadius`. Nothing is drawn outside the rectangle.
    void InnerGlow(float x, float y, float width, float height, const glm::vec4& color, float glowWidth,
                   float cornerRadius);

    // A line `thickness` points wide along the inside of a rectangle's edge,
    // which follows `cornerRadius`; its inner edge is rounded by what is left
    // of the radius. Both edges are a pixel soft, and nothing is drawn outside
    // the rectangle.
    void StrokeRect(float x, float y, float width, float height, const glm::vec4& color, float thickness,
                    float cornerRadius = 0.0f);

    // A PNG (or any image stb_image reads) as a texture, sampled linearly
    // without mipmaps as the editor's icons are; invalid, and logged, when it
    // will not decode. The painter keeps it and Release frees it.
    TextureLoader::Texture LoadPicture(const std::string& path);

    // A picture as a template: its alpha times the tint's, in the tint's
    // colour (an icon). `isSnapped` puts its corners on whole pixels, as an
    // icon at a small size is drawn so it does not shimmer as it moves.
    void DrawTemplate(const TextureLoader::Texture& image, float x, float y, float width, float height,
                      const glm::vec4& tint, bool isSnapped = false);

    // A picture in its own colours, times the tint's.
    void DrawPicture(const TextureLoader::Texture& image, float x, float y, float width, float height,
                   const glm::vec4& tint = glm::vec4(1.0f));

    // A shape in a colour, its edge a pixel soft at any size: `distances` is a
    // picture of how far each of its pixels is from the shape's outline, as a
    // glyph's cell in the text's atlas is (GlyphAtlas::EdgeValue on the
    // outline, more inside), `distancePerTexel` more a pixel of the picture
    // further in. A stroke thinner than a window pixel is as much fainter.
    void DrawOutline(const TextureLoader::Texture& distances, float distancePerTexel, float x, float y, float width,
                     float height, const glm::vec4& color);

    // A level line `width` points long whose thickness changes along it, as
    // much above `middleY` as below: `thin` points where the row `line` of
    // `profile` (0 its top row, one row a line) is black, `thick` where it is
    // white. Thinner than a pixel, it is as much fainter.
    void DrawSwellingLine(const TextureLoader::Texture& profile, int line, float x, float middleY, float width,
                          float thin, float thick, const glm::vec4& color);

    // A font file read for text, as a handle for TextWidth and DrawTextLine; -1,
    // logged, when it will not read. Asking again for the same path answers
    // the same handle.
    int LoadFont(const std::string& path);

    // How wide a line of `text` is at a line height of `size` points: the
    // font's ascent to its descent is `size`, as the editor's text scale
    // times 32 is (game-ui.md D5). 0 for a font that did not read.
    float TextWidth(int font, const std::string& text, float size) const;

    // A line of `text` starting at `x`, standing on `baseline`, `size` points
    // from its ascent to its descent.
    void DrawTextLine(int font, const std::string& text, float x, float baseline, float size, const glm::vec4& color);

    // Frees every program, buffer, texture and atlas it made. Drawing after
    // it makes them again.
    void Release();

private:
    // What a draw asks of the one program: the shape, and where on the quad
    // a texture is read.
    enum class Mode
    {
        Fill = 0,
        Glow = 1,
        Template = 2,
        Image = 3,
        Glyph = 4,
        Stroke = 5,
        Swell = 6,
    };

    struct LoadedFont;

    bool EnsureProgram();
    // One quad over `x`, `y`, `width`, `height` points, grown by `margin`
    // points on every side, with the texture's corners at `uvRect` (left,
    // top, right, bottom).
    void DrawQuad(Mode mode, float x, float y, float width, float height, float margin, const glm::vec4& color,
                  GLuint texture, const glm::vec4& uvRect, float cornerRadius = 0.0f, float glowWidth = 0.0f);

    int windowWidth = 0;
    int windowHeight = 0;
    // Framebuffer pixels to a window point: 2 on a Retina display, the
    // display's scale on Windows.
    float pixelsPerPoint = 1.0f;

    GLuint program = 0;
    GLuint vertexArray = 0;
    GLuint vertexBuffer = 0;
    GLint locationProjection = -1;
    GLint locationRect = -1;
    GLint locationUvRect = -1;
    GLint locationShapeRect = -1;
    GLint locationColor = -1;
    GLint locationMode = -1;
    GLint locationCornerRadius = -1;
    GLint locationGlowWidth = -1;
    GLint locationPixelWidth = -1;
    GLint locationGlyphEdge = -1;
    GLint locationTexture = -1;

    std::vector<TextureLoader::Texture> images;
    std::vector<std::unique_ptr<LoadedFont>> fonts;
};
