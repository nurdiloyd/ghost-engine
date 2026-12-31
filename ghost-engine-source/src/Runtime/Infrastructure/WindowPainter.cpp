#include "Infrastructure/WindowPainter.h"

#include "Contexts/Services/LogService.h"
#include "Infrastructure/GLProgram.h"
#include "Text/Font.h"
#include "Text/GlyphAtlas.h"
#include "Text/TextLayout.h"

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <cmath>

namespace
{
    const char* kVertexShader = R"(
#version 330 core
// A corner of the unit quad.
layout (location = 0) in vec2 aCorner;
uniform mat4 u_projection;
// The quad, in window points: x, y, width, height.
uniform vec4 u_rect;
// Where the texture's corners fall on it: left, top, right, bottom.
uniform vec4 u_uvRect;
out vec2 vPoint;
out vec2 vUv;
void main()
{
    vPoint = u_rect.xy + aCorner * u_rect.zw;
    vUv = mix(u_uvRect.xy, u_uvRect.zw, aCorner);
    gl_Position = u_projection * vec4(vPoint, 0.0, 1.0);
}
)";

    const char* kFragmentShader = R"(
#version 330 core
in vec2 vPoint;
in vec2 vUv;
out vec4 FragColor;
// WindowPainter::Mode: 0 a fill, 1 an inner glow, 2 a template, 3 a picture,
// 4 a glyph (u_glowWidth what a pixel is worth of its distances, 0 to have it
// worked out), 5 a stroke (u_glowWidth its thickness), 6 a line that swells
// (u_cornerRadius its least thickness, u_glowWidth its most).
uniform int u_mode;
uniform vec4 u_color;
// The shape's own rectangle in window points, which its quad is grown past so
// the soft edge has room.
uniform vec4 u_shapeRect;
uniform float u_cornerRadius;
uniform float u_glowWidth;
// A framebuffer pixel, in points: how soft an edge is.
uniform float u_pixelWidth;
// The glyph atlas's value on an outline (GlyphAtlas::EdgeValue).
uniform float u_glyphEdge;
uniform sampler2D u_texture;

// A box `halfSize` either side of the centre, its corners rounded by `radius`;
// negative inside it.
float RoundedBoxDistance(vec2 position, vec2 halfSize, float radius)
{
    vec2 corner = abs(position) - halfSize + vec2(radius);
    return length(max(corner, 0.0)) + min(max(corner.x, corner.y), 0.0) - radius;
}

void main()
{
    if (u_mode == 2 || u_mode == 3)
    {
        // A template's alpha blends the colour it is drawn in; a picture keeps
        // its own colours, times the tint's.
        vec4 texel = texture(u_texture, vUv);
        vec3 color = (u_mode == 3) ? texel.rgb * u_color.rgb : u_color.rgb;
        FragColor = vec4(color, texel.a * u_color.a);
        return;
    }
    if (u_mode == 4)
    {
        // The atlas holds how far each texel is from the glyph's outline: the
        // edge is where that crosses u_glyphEdge, a pixel soft. Worked out from
        // the neighbours, a pixel is worth nothing where two of them lie as far
        // from the middle of a stroke thinner than they are, and the stroke is
        // lost: whoever draws that small says what it is worth.
        float signedDistance = u_glyphEdge - texture(u_texture, vUv).r;
        float pixel = max(u_glowWidth > 0.0 ? u_glowWidth : fwidth(signedDistance), 1e-6);
        float glyphCoverage = clamp(0.5 - signedDistance / pixel, 0.0, 1.0);
        if (glyphCoverage <= 0.0)
        {
            discard;
        }
        FragColor = vec4(u_color.rgb, u_color.a * glyphCoverage);
        return;
    }
    if (u_mode == 6)
    {
        // How much of the pixel's height the line covers, which holds for one
        // thinner than the pixel too.
        float halfThickness = 0.5 * mix(u_cornerRadius, u_glowWidth, texture(u_texture, vUv).r);
        float away = abs(vPoint.y - (u_shapeRect.y + 0.5 * u_shapeRect.w));
        float covered = min(away + 0.5 * u_pixelWidth, halfThickness) - max(away - 0.5 * u_pixelWidth, -halfThickness);
        float lineCoverage = clamp(covered / u_pixelWidth, 0.0, 1.0);
        if (lineCoverage <= 0.0)
        {
            discard;
        }
        FragColor = vec4(u_color.rgb, u_color.a * lineCoverage);
        return;
    }

    vec2 halfSize = u_shapeRect.zw * 0.5;
    vec2 position = vPoint - (u_shapeRect.xy + halfSize);
    float radius = min(u_cornerRadius, min(halfSize.x, halfSize.y));
    float distance = RoundedBoxDistance(position, halfSize, radius);
    float coverage = clamp(0.5 - distance / u_pixelWidth, 0.0, 1.0);
    if (u_mode == 1)
    {
        // Strongest at the edge and falling off with the square of the depth,
        // so it dies away softly rather than ending in a ramp. The depth is
        // measured from a rounder copy of the shape: every contour inside a
        // rounded rectangle has a corner tighter than the edge's by its depth,
        // so a glow deeper than the corner came to a point at each one.
        float falloffRadius = min(max(radius, u_glowWidth * 1.5), min(halfSize.x, halfSize.y));
        float depth = max(-RoundedBoxDistance(position, halfSize, falloffRadius), 0.0);
        float falloff = 1.0 - clamp(depth / u_glowWidth, 0.0, 1.0);
        float glowAlpha = u_color.a * falloff * falloff * coverage;
        if (glowAlpha <= 0.0)
        {
            discard;
        }
        FragColor = vec4(u_color.rgb, glowAlpha);
        return;
    }
    if (u_mode == 5)
    {
        // The shape less a copy of it inset by the thickness, whose corners
        // are rounded by what is left of the radius, so the line keeps its
        // width round a corner.
        float inner = RoundedBoxDistance(position, max(halfSize - vec2(u_glowWidth), vec2(0.0)),
                                         max(radius - u_glowWidth, 0.0));
        float innerCoverage = clamp(0.5 - inner / u_pixelWidth, 0.0, 1.0);
        float strokeAlpha = u_color.a * coverage * (1.0 - innerCoverage);
        if (strokeAlpha <= 0.0)
        {
            discard;
        }
        FragColor = vec4(u_color.rgb, strokeAlpha);
        return;
    }
    if (coverage <= 0.0)
    {
        discard;
    }
    FragColor = vec4(u_color.rgb, u_color.a * coverage);
}
)";

    // How far a shape's quad reaches past it, in points, so its soft edge is
    // drawn whole; the editor's GUI's panels reach as far.
    const float kEdgeMargin = 2.0f;

    // A picture is uploaded as TextureLoader decodes it, its bottom row first,
    // so its top is at v = 1.
    const glm::vec4 kPictureUvRect(0.0f, 1.0f, 1.0f, 0.0f);

    float SnapToPixel(float points, float pixelsPerPoint)
    {
        return std::round(points * pixelsPerPoint) / pixelsPerPoint;
    }
}

struct WindowPainter::LoadedFont
{
    std::string path;
    // Null for a file that did not read, so it is not read again.
    std::unique_ptr<GhostText::Font> font;
    std::unique_ptr<GhostText::GlyphAtlas> atlas;
};

WindowPainter::WindowPainter() = default;

WindowPainter::~WindowPainter() = default;

void WindowPainter::Prepare()
{
    EnsureProgram();
}

void WindowPainter::Begin(int windowWidthPoints, int windowHeightPoints, int framebufferWidth, int framebufferHeight)
{
    windowWidth = windowWidthPoints;
    windowHeight = windowHeightPoints;
    pixelsPerPoint = (windowHeightPoints > 0 && framebufferHeight > 0)
                         ? static_cast<float>(framebufferHeight) / static_cast<float>(windowHeightPoints)
                         : 1.0f;

    glViewport(0, 0, framebufferWidth, framebufferHeight);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
}

void WindowPainter::End()
{
    glBindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glUseProgram(0);
    glDisable(GL_BLEND);
    glEnable(GL_DEPTH_TEST);
}

void WindowPainter::FillRect(float x, float y, float width, float height, const glm::vec4& color, float cornerRadius)
{
    DrawQuad(Mode::Fill, x, y, width, height, kEdgeMargin, color, 0, glm::vec4(0.0f), cornerRadius);
}

void WindowPainter::InnerGlow(float x, float y, float width, float height, const glm::vec4& color, float glowWidth,
                              float cornerRadius)
{
    // A width of nothing would divide the falloff by zero.
    if (glowWidth <= 0.0f)
    {
        return;
    }
    DrawQuad(Mode::Glow, x, y, width, height, kEdgeMargin, color, 0, glm::vec4(0.0f), cornerRadius, glowWidth);
}

void WindowPainter::StrokeRect(float x, float y, float width, float height, const glm::vec4& color, float thickness,
                              float cornerRadius)
{
    if (thickness <= 0.0f)
    {
        return;
    }
    DrawQuad(Mode::Stroke, x, y, width, height, kEdgeMargin, color, 0, glm::vec4(0.0f), cornerRadius, thickness);
}

TextureLoader::Texture WindowPainter::LoadPicture(const std::string& path)
{
    TextureLoader::Texture image;
    TextureLoader::Pixels pixels;
    if (!TextureLoader::Decode(path, pixels))
    {
        return image;
    }

    glGenTextures(1, &image.id);
    glBindTexture(GL_TEXTURE_2D, image.id);
    // Linear and without mipmaps, as the editor's icons are sampled: a
    // pointer a few points across from a picture of 48 pixels.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, pixels.width, pixels.height, 0, GL_RGBA, GL_UNSIGNED_BYTE,
                 pixels.rgba.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);

    image.width = pixels.width;
    image.height = pixels.height;
    images.push_back(image);
    return image;
}

void WindowPainter::DrawTemplate(const TextureLoader::Texture& image, float x, float y, float width, float height,
                                 const glm::vec4& tint, bool isSnapped)
{
    if (isSnapped)
    {
        x = SnapToPixel(x, pixelsPerPoint);
        y = SnapToPixel(y, pixelsPerPoint);
        width = SnapToPixel(width, pixelsPerPoint);
        height = SnapToPixel(height, pixelsPerPoint);
    }
    DrawQuad(Mode::Template, x, y, width, height, 0.0f, tint, image.id, kPictureUvRect);
}

void WindowPainter::DrawPicture(const TextureLoader::Texture& image, float x, float y, float width, float height,
                              const glm::vec4& tint)
{
    DrawQuad(Mode::Image, x, y, width, height, 0.0f, tint, image.id, kPictureUvRect);
}

void WindowPainter::DrawOutline(const TextureLoader::Texture& distances, float distancePerTexel, float x, float y,
                                float width, float height, const glm::vec4& color)
{
    const float texelsPerPixel = static_cast<float>(distances.width) / std::max(width * pixelsPerPoint, 1.0f);
    DrawQuad(Mode::Glyph, x, y, width, height, 0.0f, color, distances.id, kPictureUvRect, 0.0f,
             distancePerTexel * texelsPerPixel);
}

void WindowPainter::DrawSwellingLine(const TextureLoader::Texture& profile, int line, float x, float middleY,
                                     float width, float thin, float thick, const glm::vec4& color)
{
    if (profile.height <= 0)
    {
        return;
    }
    // The middle of the line's own row, so its neighbours' are never mixed in.
    const float row = 1.0f - (static_cast<float>(line) + 0.5f) / static_cast<float>(profile.height);
    // Tall enough for the soft edge, which a textured quad's margin is not.
    const float height = std::max(thin, thick) + kEdgeMargin * 2.0f;
    DrawQuad(Mode::Swell, x, middleY - height / 2.0f, width, height, 0.0f, color, profile.id,
             glm::vec4(0.0f, row, 1.0f, row), thin, thick);
}

int WindowPainter::LoadFont(const std::string& path)
{
    for (size_t index = 0; index < fonts.size(); ++index)
    {
        if (fonts[index]->path == path)
        {
            return (fonts[index]->font != nullptr) ? static_cast<int>(index) : -1;
        }
    }

    std::unique_ptr<LoadedFont> loaded = std::make_unique<LoadedFont>();
    loaded->path = path;
    std::unique_ptr<GhostText::Font> font = std::make_unique<GhostText::Font>();
    bool isRead = font->Load(path);
    if (isRead)
    {
        loaded->font = std::move(font);
        loaded->atlas = std::make_unique<GhostText::GlyphAtlas>(*loaded->font);
    }
    else
    {
        LogService::Error("[WindowPainter] Could not read the font: " + path);
    }
    fonts.push_back(std::move(loaded));
    return isRead ? static_cast<int>(fonts.size()) - 1 : -1;
}

float WindowPainter::TextWidth(int font, const std::string& text, float size) const
{
    if (font < 0 || font >= static_cast<int>(fonts.size()) || fonts[font]->font == nullptr)
    {
        return 0.0f;
    }
    return GhostText::TextLayout::Width(*fonts[font]->font, text) * size;
}

void WindowPainter::DrawTextLine(int font, const std::string& text, float x, float baseline, float size,
                             const glm::vec4& color)
{
    if (font < 0 || font >= static_cast<int>(fonts.size()) || fonts[font]->font == nullptr || text.empty())
    {
        return;
    }

    LoadedFont& loaded = *fonts[font];
    GhostText::LaidLine line = GhostText::TextLayout::Lay(*loaded.font, text, GhostText::TextAlign::Left);
    std::vector<int> glyphs;
    glyphs.reserve(line.glyphs.size());
    for (const GhostText::LaidGlyph& laid : line.glyphs)
    {
        glyphs.push_back(laid.glyph);
    }
    // Every glyph baked before any is drawn: a bake may grow the atlas, which
    // moves the cells already in it.
    loaded.atlas->EnsureCells(glyphs);

    for (const GhostText::LaidGlyph& laid : line.glyphs)
    {
        const GhostText::GlyphCell& cell = loaded.atlas->Cell(laid.glyph);
        if (cell.isEmpty)
        {
            continue;
        }
        // The quad in line units, y up about the line's middle; the window's
        // y is down from the baseline.
        GhostText::GlyphQuad quad = GhostText::TextLayout::QuadOf(line, laid, cell);
        float left = x + quad.left * size;
        float top = baseline - (quad.top - line.baselineY) * size;
        float width = (quad.right - quad.left) * size;
        float height = (quad.top - quad.bottom) * size;
        DrawQuad(Mode::Glyph, left, top, width, height, 0.0f, color, loaded.atlas->Texture(),
                 glm::vec4(quad.uLeft, quad.vTop, quad.uRight, quad.vBottom));
    }
}

void WindowPainter::Release()
{
    for (TextureLoader::Texture& image : images)
    {
        TextureLoader::Release(image);
    }
    images.clear();
    for (std::unique_ptr<LoadedFont>& loaded : fonts)
    {
        if (loaded->atlas != nullptr)
        {
            loaded->atlas->Release();
        }
    }
    fonts.clear();

    if (vertexBuffer != 0)
    {
        glDeleteBuffers(1, &vertexBuffer);
        vertexBuffer = 0;
    }
    if (vertexArray != 0)
    {
        glDeleteVertexArrays(1, &vertexArray);
        vertexArray = 0;
    }
    if (program != 0)
    {
        GLProgram::ReleaseProgram(program);
        program = 0;
    }
}

bool WindowPainter::EnsureProgram()
{
    if (program != 0)
    {
        return true;
    }

    program = GLProgram::LinkProgram(kVertexShader, kFragmentShader, "window painter");
    if (program == 0)
    {
        return false;
    }
    locationProjection = glGetUniformLocation(program, "u_projection");
    locationRect = glGetUniformLocation(program, "u_rect");
    locationUvRect = glGetUniformLocation(program, "u_uvRect");
    locationShapeRect = glGetUniformLocation(program, "u_shapeRect");
    locationColor = glGetUniformLocation(program, "u_color");
    locationMode = glGetUniformLocation(program, "u_mode");
    locationCornerRadius = glGetUniformLocation(program, "u_cornerRadius");
    locationGlowWidth = glGetUniformLocation(program, "u_glowWidth");
    locationPixelWidth = glGetUniformLocation(program, "u_pixelWidth");
    locationGlyphEdge = glGetUniformLocation(program, "u_glyphEdge");
    locationTexture = glGetUniformLocation(program, "u_texture");

    // The unit quad as two triangles; every draw places it by u_rect.
    const float corners[] = {
        0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f,
        0.0f, 0.0f, 1.0f, 1.0f, 1.0f, 0.0f,
    };
    glGenVertexArrays(1, &vertexArray);
    glGenBuffers(1, &vertexBuffer);
    glBindVertexArray(vertexArray);
    glBindBuffer(GL_ARRAY_BUFFER, vertexBuffer);
    glBufferData(GL_ARRAY_BUFFER, sizeof(corners), corners, GL_STATIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), nullptr);
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    return true;
}

void WindowPainter::DrawQuad(Mode mode, float x, float y, float width, float height, float margin,
                             const glm::vec4& color, GLuint texture, const glm::vec4& uvRect, float cornerRadius,
                             float glowWidth)
{
    bool needsTexture = (mode == Mode::Template || mode == Mode::Image || mode == Mode::Glyph || mode == Mode::Swell);
    if (windowWidth <= 0 || windowHeight <= 0 || width <= 0.0f || height <= 0.0f || (needsTexture && texture == 0))
    {
        return;
    }
    if (!EnsureProgram())
    {
        return;
    }

    glUseProgram(program);
    glm::mat4 projection =
        glm::ortho(0.0f, static_cast<float>(windowWidth), static_cast<float>(windowHeight), 0.0f);
    glUniformMatrix4fv(locationProjection, 1, GL_FALSE, glm::value_ptr(projection));
    glUniform4f(locationRect, x - margin, y - margin, width + margin * 2.0f, height + margin * 2.0f);
    // The texture's corners stretched over the grown quad would shift it, so
    // a textured quad is never grown.
    glUniform4fv(locationUvRect, 1, glm::value_ptr(uvRect));
    glUniform4f(locationShapeRect, x, y, width, height);
    glUniform4fv(locationColor, 1, glm::value_ptr(color));
    glUniform1i(locationMode, static_cast<int>(mode));
    glUniform1f(locationCornerRadius, std::max(cornerRadius, 0.0f));
    glUniform1f(locationGlowWidth, glowWidth);
    glUniform1f(locationPixelWidth, 1.0f / std::max(pixelsPerPoint, 1.0f));
    glUniform1f(locationGlyphEdge, GhostText::GlyphAtlas::EdgeValue());
    glUniform1i(locationTexture, 0);

    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, needsTexture ? texture : 0);
    glBindVertexArray(vertexArray);
    glDrawArrays(GL_TRIANGLES, 0, 6);
}
