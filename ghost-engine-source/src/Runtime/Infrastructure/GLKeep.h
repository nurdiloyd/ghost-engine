#pragma once

#include <glad/glad.h>

#include <string>

// GL objects a renderer gives up and the next one of the same window takes
// back, so a build that lands does not make them again (editor-performance.md
// M7): the old game and its renderer go and the new ones come in one frame,
// against the same context, and a sun's shadow map alone (4 096 x 4 096, four
// layers) took that frame about 10 ms to make. Programs are kept by
// GLProgram::ReleaseProgram; this keeps the rest, by a key the owner names
// (its kind and its size), for a few seconds only: a target this large is
// not held while no game wants it.
//
// MAIN THREAD ONLY, like every GL call.
namespace GLKeep
{
    // A texture and what an owner made with it.
    struct Objects
    {
        GLuint texture = 0;
        GLuint framebuffer = 0;
        GLuint sampler = 0;
    };

    // Keeps the objects for the next Take of the same key; deletes them at
    // once after LetGoOfAll. One set a key: a second replaces the first,
    // which is deleted.
    void Keep(const std::string& key, const Objects& objects);

    // The objects kept under the key, handed over and no longer kept; false
    // when there are none.
    bool Take(const std::string& key, Objects& outObjects);

    // Deletes what was kept more than a few seconds ago: every frame
    // (GameHost::Update).
    void LetGoOfStale();

    // Deletes everything kept, and keeps nothing from then on: before the
    // window goes (GLProgram::EndWarmUp).
    void LetGoOfAll();
}
