#pragma once

// What a game asks the editor to draw over its world while gizmos are on
// (sands-engine.md E53): lines in world space, each in its own colour and
// width (E59), as Unity's OnDrawGizmos draws them. Not an object and not the game's picture:
// the editor draws them after the game's pass and before its own overlay,
// where the world hides them only in part (a line behind the world shown
// faint), and nothing of them is saved, listed or picked.
//
// GameHost keeps one and hands it to IGame::DrawGizmos, cleared, every frame
// gizmos are on for the view being drawn, and draws whatever the game added
// in one call. Header only: the game's module fills it and the runtime reads
// it, and neither calls the other's code through it.
//
// MAIN THREAD ONLY, as everything a game is handed in its frame.

#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

// One end of a gizmo line: a world point, its colour, as GL's normalized
// bytes (red in the lowest byte, so the first in memory on every machine the
// engine builds for), and how wide its line is drawn, in window points (both
// ends of a line carry the same; E59). The editor draws each line as a band
// that wide across the screen at any distance, its edges smoothed.
struct GizmoVertex
{
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    std::uint32_t color = 0;
    float widthPoints = 1.0f;
};

class GameGizmos
{
public:
    // The most lines a frame draws. A game that adds more has the rest left
    // out, counted in DroppedLineCount, rather than a frame that stalls.
    static constexpr std::size_t MostLines = 400000;

    // A segment between two world points, in a colour (straight alpha; 1 is
    // drawn whole where nothing hides it), `widthPoints` wide on the screen
    // (window points; under 1 drawn as 1 pixel).
    void Line(const glm::vec3& from, const glm::vec3& to, const glm::vec4& color, float widthPoints = 1.0f)
    {
        if (vertices.size() >= MostLines * 2)
        {
            droppedLines++;
            return;
        }
        std::uint32_t packed = Pack(color);
        vertices.push_back(GizmoVertex{from.x, from.y, from.z, packed, widthPoints});
        vertices.push_back(GizmoVertex{to.x, to.y, to.z, packed, widthPoints});
    }

    // A polyline through `count` points, closed back to the first when asked.
    void Polyline(const glm::vec3* points, std::size_t count, bool isClosed, const glm::vec4& color,
                  float widthPoints = 1.0f)
    {
        for (std::size_t index = 1; index < count; index++)
        {
            Line(points[index - 1], points[index], color, widthPoints);
        }
        if (isClosed && count > 2)
        {
            Line(points[count - 1], points[0], color, widthPoints);
        }
    }

    // The twelve edges of a box square to the world's axes, by its centre and
    // its half-extents.
    void Box(const glm::vec3& center, const glm::vec3& halfExtents, const glm::vec4& color,
             float widthPoints = 1.0f)
    {
        glm::vec3 corners[8];
        for (int corner = 0; corner < 8; corner++)
        {
            corners[corner] = center + glm::vec3(((corner & 1) != 0) ? halfExtents.x : -halfExtents.x,
                                                  ((corner & 2) != 0) ? halfExtents.y : -halfExtents.y,
                                                  ((corner & 4) != 0) ? halfExtents.z : -halfExtents.z);
        }
        for (int corner = 0; corner < 8; corner++)
        {
            for (int axisBit = 1; axisBit < 8; axisBit <<= 1)
            {
                if ((corner & axisBit) == 0)
                {
                    Line(corners[corner], corners[corner | axisBit], color, widthPoints);
                }
            }
        }
    }

    // An arrow from `from` to `to`, its head two short strokes back from the
    // tip, `headLength` long, in the plane of the shaft and the world's up
    // (or its X where the shaft is upright).
    void Arrow(const glm::vec3& from, const glm::vec3& to, float headLength, const glm::vec4& color,
               float widthPoints = 1.0f)
    {
        Line(from, to, color, widthPoints);
        glm::vec3 shaft = to - from;
        float length = glm::length(shaft);
        if (length <= 0.0f)
        {
            return;
        }
        glm::vec3 direction = shaft / length;
        glm::vec3 helper = (std::abs(direction.y) < 0.9f) ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f);
        glm::vec3 side = glm::normalize(glm::cross(direction, helper));
        float head = std::min(headLength, length * 0.5f);
        Line(to, to - (direction * head) + (side * head * 0.5f), color, widthPoints);
        Line(to, to - (direction * head) - (side * head * 0.5f), color, widthPoints);
    }

    // Everything added since the last Clear, two vertices a line.
    const std::vector<GizmoVertex>& Vertices() const { return vertices; }
    std::size_t LineCount() const { return vertices.size() / 2; }
    std::size_t DroppedLineCount() const { return droppedLines; }

    // Empties the list and keeps its room, so a frame allocates nothing that
    // the frame before had.
    void Clear()
    {
        vertices.clear();
        droppedLines = 0;
    }

private:
    static std::uint32_t Pack(const glm::vec4& color)
    {
        glm::vec4 clamped = glm::clamp(color, glm::vec4(0.0f), glm::vec4(1.0f));
        std::uint32_t red = static_cast<std::uint32_t>(clamped.r * 255.0f + 0.5f);
        std::uint32_t green = static_cast<std::uint32_t>(clamped.g * 255.0f + 0.5f);
        std::uint32_t blue = static_cast<std::uint32_t>(clamped.b * 255.0f + 0.5f);
        std::uint32_t alpha = static_cast<std::uint32_t>(clamped.a * 255.0f + 0.5f);
        return red | (green << 8) | (blue << 16) | (alpha << 24);
    }

    std::vector<GizmoVertex> vertices;
    std::size_t droppedLines = 0;
};
