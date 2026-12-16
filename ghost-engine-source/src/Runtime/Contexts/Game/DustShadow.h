#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>

#include <vector>

// The shade dust casts (sands-engine.md E121): on the ground, on what stands
// in it and on the dust itself.
//
// The sun's cascades hold a depth, and a puff has none: light goes through it
// and comes out weaker. So this is a map of how much dust the sun's rays cross
// and where along them it lies. Seen from the sun, over the dust near the
// camera, each puff adds to every texel it covers its optical depth there (the
// light left past it is e to the minus that), and that times how far toward
// the sun it is, and times the square of that. The three say the mean and the
// spread of the dust along a ray, and a point takes the share of it that lies
// nearer the sun, as if it were spread evenly about its mean: all of it on the
// ground under a cloud, half of it in the cloud's middle, none on its sunlit
// side. A rope of puffs is then one body with a lit side and a shaded one, and
// not a row of discs each lit alike.
//
// Made every frame there is dust that casts (ParticleSystemComponent's
// dustShade), over a square no larger than that dust needs. Read by
// SceneRenderer's object program and by the puffs' through ReceiverGlsl's
// DustSunShare.
//
// MAIN THREAD ONLY, with the context current.
class DustShadow
{
public:
    // One puff that casts: where it is in the world, from its centre to its
    // edge, how much longer either end of its long axis reaches (none, a
    // ball), and its optical depth through the middle.
    struct Caster
    {
        glm::vec3 place = glm::vec3(0.0f);
        float radius = 0.5f;
        glm::vec3 stretch = glm::vec3(0.0f);
        float depth = 0.0f;
    };

    ~DustShadow();

    // Draws the map of these under this sun. False when there is none to
    // read: no caster near enough to the camera, the sun at or under the
    // horizon, or a program or a target the driver refused. The viewport, the
    // bound framebuffer, the program and the blending are put back.
    bool Update(const std::vector<Caster>& casters, const glm::vec3& towardSun, const glm::vec3& cameraEye);

    // Hands a program its uniforms and binds the map on `unit`; with `isOn`
    // false the program is told there is none.
    void Use(GLuint program, int unit, bool isOn) const;

    // The GLSL a program reads it with, in either stage: DustSunShare.
    static const char* ReceiverGlsl();

    void Release();

private:
    bool EnsureProgram();
    bool EnsureTarget();

    GLuint drawProgram = 0;
    bool hasFailed = false;
    GLuint vertexArray = 0;
    GLuint buffer = 0;
    GLuint texture = 0;
    GLuint framebuffer = 0;
    std::vector<float> upload;

    // Where the map lies: the world's point at its middle, the map's right
    // and up and the way to the sun, and its side in metres.
    glm::vec3 middle = glm::vec3(0.0f);
    glm::vec3 right = glm::vec3(1.0f, 0.0f, 0.0f);
    glm::vec3 up = glm::vec3(0.0f, 0.0f, 1.0f);
    glm::vec3 sun = glm::vec3(0.0f, 1.0f, 0.0f);
    float spanMetres = 0.0f;
    bool hasMap = false;
};
