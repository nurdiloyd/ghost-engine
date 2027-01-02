#pragma once
#include <glad/glad.h>
#include <glm/glm.hpp>

#include <entt/entt.hpp>

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

class SceneService;

// PICTURES PAINTED ON SURFACES (the Decal component, SceneSpec.h's DecalSpec):
// a stamp on a floor, an arrow, a number on a wall.
//
// A decal is not drawn over the picture but is the surface's own colour there:
// the object program, and the ground's own (GroundProgram), ask at each point
// which decals lie on it and mix their paint into the surface before it is lit.
// So it takes every light the surface does, the sun's shadow, a lamp, the
// night, the relief and the joints of a floor, its polish and its water, and
// what lies over the surface lies over it: a ground layer's sand hides it and
// bares it again as it is taken away. Laid over the lit picture by a pass of
// its own instead, pale paint on dark stones would be the stones' light made
// up to twenty times as bright, each stone in its own hue and the sky's shine
// on it with it.
//
// What a decal is on is named, never guessed: the ground (every Heightfield)
// or one object by its name, so whatever stands on a painted floor or leans on
// a painted wall is not painted.
//
// As many as a scene likes. They are found by a map of the ground round the
// camera, a cell of two metres naming those over it, so a point where there is
// none costs one read, and a scene with no Decal near compiles none of it into
// the ground's program.
//
// MAIN THREAD ONLY, with the context current.
class SceneDecals
{
public:
    // The functions the object program lays them with (LayDecals), for its
    // fragment stage, before its main.
    static const char* Source();

    // The surface every Heightfield is, for SurfaceOf's caller.
    static constexpr int GroundSurface = 0;
    static constexpr int NoSurface = -1;

    // The frame's decals gathered round the camera, and their map and their
    // pictures sent where they changed. None while `isShown` is false.
    void Update(SceneService& scene, const glm::vec3& cameraEye, bool isShown);

    // With the object program in use: what it reads them by, and on no surface
    // until UseSurface says so.
    void Use(GLuint program);
    void UseSurface(int surface) const;

    // Whether any is on an object, and the number of the one this is, or
    // NoSurface where none is on it.
    bool HasObjectSurfaces() const { return !objectSurfaces.empty(); }
    int SurfaceOf(entt::entity entity) const;

    // For get_state: how many the last frame could show, and their pictures.
    int Count() const { return static_cast<int>(records.size()); }
    int ImageCount() const { return static_cast<int>(layers.size()); }

    void Release();

private:
    // One decal as the program reads it: six texels of four numbers.
    struct Record
    {
        float values[24] = {};
    };
    // One the frame found, before the nearest are kept.
    struct Found
    {
        Record record;
        std::string imageName;
        int order = 0;
        float distance = 0.0f;
    };

    // A picture in the array: the texture it was copied from and which reading
    // of its file that was (AssetService::TextureGeneration).
    struct Layer
    {
        std::string name;
        GLuint texture = 0;
        unsigned long long generation = 0;
    };

    void UpdateImages(const std::vector<std::string>& names);
    void CopyImages(const std::vector<GLuint>& textures, GLenum format, int side, int levels);
    void DrawImages(const std::vector<GLuint>& textures, int side);
    void SendMap();

    // Whether the scene has a Decal at all, near or not: the ground's program
    // keeps to one variant as the camera comes and goes.
    bool hasAny = false;
    std::vector<Record> records;
    std::unordered_map<std::uint32_t, int> objectSurfaces;
    // What the map was last made of.
    std::vector<Record> sentRecords;
    glm::vec2 sentCorner = glm::vec2(0.0f);
    glm::vec2 corner = glm::vec2(0.0f);
    std::vector<std::uint32_t> mapTexels;
    GLuint mapTexture = 0;

    // The pictures in the array, a layer each.
    std::vector<Layer> layers;
    GLuint imageArray = 0;
    GLuint copyProgram = 0;
    GLuint copyVertexArray = 0;

    GLuint usedProgram = 0;
    GLint locOn = -1;
    GLint locSurface = -1;
    GLint locMap = -1;
    GLint locImages = -1;
    GLint locCells = -1;
};
