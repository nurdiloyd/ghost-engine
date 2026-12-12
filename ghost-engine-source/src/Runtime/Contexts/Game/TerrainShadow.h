#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>

// The shadow a heightfield's ground casts far past the sun's cascades
// (graphics-quality.md M3).
//
// The cascades end 100 m from the camera and take casters 100 m toward the
// sun, so under a low sun no dune shaded the next, and a ridge a few hundred
// metres off never reached the ground at one's feet. A heightfield says its
// own shadow exactly: over a point of the ground, everything above some
// height is in the sun and everything below it is not. That height, for
// every point of the field, is this map:
//
//   lit(p) = the highest of  height(p + t * toward the sun) - t * tan(sun's elevation)
//
// over every distance t. It is worked out by doubling: a pass takes each
// texel's value and the value a stride toward the sun less the stride's
// drop, the stride twice the last one's, so ten passes look 1023 texels
// toward the sun. Two heights are kept, for the sun's lower limb and for its
// upper: above the first a point sees all of the sun's disk, below the
// second none of it, and between them the share is the penumbra, wider the
// farther its caster.
//
// The first few metres toward the sun are left out: what stands that near
// is the cascades' to shade, at the ground's own finer detail, and a map of
// a sample a metre would shade the slope it lies on with its own steps.
//
// It is made again when the sun has moved a twentieth of a degree, and
// every half second, since a game digs its ground (ten passes over a field
// 2048 samples a side). Read by SceneRenderer's object program through
// ReceiverGlsl's TerrainSunVisibility.
//
// MAIN THREAD ONLY, with the context current.
class TerrainShadow
{
public:
    // A heightfield as the renderer holds it: its samples (R16, a height of
    // 0 to 1), where the first stands and how far apart they are, how many,
    // and the heights a sample of 0 and of 1 stand at.
    struct Field
    {
        GLuint samples = 0;
        glm::vec2 origin = glm::vec2(0.0f);
        float sampleMetres = 1.0f;
        glm::ivec2 size = glm::ivec2(0);
        float lowest = 0.0f;
        float range = 0.0f;
    };

    ~TerrainShadow();

    // Makes the map for this field under this sun, when it is due. False
    // when there is none to read: no field, the sun at or under the
    // horizon, or programs the driver refused. The viewport, the bound
    // framebuffer and program are put back.
    bool Update(const Field& field, const glm::vec3& towardSun, float sunAngularDiameterDegrees);

    // Hands a program its uniforms and binds the map on `unit`; with
    // `isOn` false the program is told there is none.
    void Use(GLuint program, int unit, bool isOn) const;

    // The GLSL a fragment program reads it with: TerrainSunVisibility.
    static const char* ReceiverGlsl();

    void Release();

private:
    bool EnsurePrograms();
    bool EnsureTargets(int width, int height);

    GLuint firstProgram = 0;
    GLuint doublingProgram = 0;
    bool hasFailed = false;
    GLuint vertexArray = 0;
    GLuint textures[2] = {};
    GLuint framebuffers[2] = {};
    int mapWidth = 0;
    int mapHeight = 0;
    // Which of the two holds the finished map.
    int finished = 0;
    bool hasMap = false;

    Field mapField;
    glm::vec3 mapSun = glm::vec3(0.0f);
    float mapDiameter = -1.0f;
    int framesSinceMade = 0;
};
