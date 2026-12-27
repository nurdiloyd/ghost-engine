#pragma once
#include <glad/glad.h>

#include <functional>
#include <string>
#include <vector>

class IGLBridge;

// Shader compilation shared by every renderer in the process. The engine's
// SceneRenderer and a hosted game's renderer both need the same three steps
// (compile, link, report), and duplicating them once was enough: this is the
// single place that knows how a failure is logged, but for a program that is
// linked elsewhere, as SkinningPass's is (FailedPrograms, below).
//
// MAIN THREAD ONLY, like every other GL call in this codebase.
namespace GLProgram
{
    // The textures one stage of a program may read on this driver
    // (GL_MAX_TEXTURE_IMAGE_UNITS), asked once, with the context current.
    // The specification promises sixteen. On Windows the context is 4.6
    // (graphics-quality.md D2) and its drivers give 32 or more, which the
    // engine requires there (GLBridge::Initialize); a Mac's gives what its
    // 4.1 gives. A program is held to this, and no longer to the sixteen
    // every driver must give (sands-engine.md E58).
    int SamplerLimit();

    // A program by its debugLabel, and the textures it reads (SamplerCounts).
    struct SamplerCount
    {
        std::string debugLabel;
        int samplers = 0;
    };

    // Compiles one stage. Returns the shader name; a compile failure is logged
    // through LogService, with the whole of the driver's reasons, and the
    // (unusable) name is still returned, matching how the renderer already
    // treated this case.
    GLuint CompileShader(GLenum shaderType, const char* shaderSource, const char* debugLabel);

    // Compiles both stages, links them, and deletes the stage objects. Returns
    // the program name whether or not it linked: the name of a program the
    // driver refused is not 0. FailedPrograms says that it was refused, or
    // the program's own GL_LINK_STATUS. A link failure is logged as a
    // stage's is, and a program that links has its samplers counted
    // (SamplerCounts).
    GLuint LinkProgram(const char* vertexShaderSource, const char* fragmentShaderSource, const char* debugLabel);

    // LinkProgram, with 0 answered for a program the driver refused, which is
    // given back: for a pass that is left out when its program is not there.
    GLuint LinkProgramOrNone(const char* vertexShaderSource, const char* fragmentShaderSource,
                             const char* debugLabel);

    // A compute program of one stage (GL 4.3, or its extension), linked as
    // LinkProgram links: a failure logged and noted, and 0 answered for it.
    GLuint LinkComputeProgram(const char* computeShaderSource, const char* debugLabel);

    // What a renderer gives back in place of glDeleteProgram. A program
    // LinkProgram or LinkComputeProgram linked whole is kept for the
    // window's life, and the next link of the same label and sources takes
    // it back with no work: a build that lands makes a new game and its new
    // renderer in one frame, against the same context, and linking its
    // programs again held that frame 35 to 50 ms (editor-performance.md
    // M7). A kept program is handed to one owner at a time, never to two,
    // and it keeps the uniforms its last owner set, so an owner sets those
    // it reads, as every renderer here does after a link. Any other program
    // (one linked elsewhere, one that failed, any after EndWarmUp) is
    // deleted. 0 is nothing.
    void ReleaseProgram(GLuint program);

    // The debugLabel of every program LinkProgram links, and of every stage
    // CompileShader compiles, that the driver refused, in the order they
    // failed, each once (sands-engine.md E58). A label leaves again when
    // LinkProgram makes its program anew and the driver takes it whole. A
    // program a driver refuses draws nothing, or the wrong thing, from then
    // on, and the log's lines of it are soon far behind: this is what
    // get_state's game.render.failedPrograms answers, empty while the driver
    // has taken them all. A program linked elsewhere is not in it:
    // SkinningPass compiles its stages here and links them itself, its
    // transform feedback's outputs named in between, so a stage of it that
    // fails is named here and a link of it that fails is not (it logs that
    // under its own name).
    const std::vector<std::string>& FailedPrograms();

    // The textures each program LinkProgram linked reads (sands-engine.md
    // E58, get_state's game.render.samplers): its active uniforms of a
    // sampler type, an array by its size, and both stages' together, since
    // GL 3.3 does not say which stage reads a uniform, so the count bounds
    // each stage. Each label once, the last link's count standing; a program
    // that did not link the last time it was made is among the failed and
    // not here. A link that succeeds does not say a stage is within the
    // driver's texture units (NVIDIA's links a stage that reads 33 against
    // its limit of 32), so this count is what a stage is held to: a program
    // that reads more than SamplerLimit, its two stages together, is
    // logged as an error when it links, with its label and its count. The
    // bar is the stricter reading: each stage of such a program may still be
    // within the limit. It is not put among the failed, which stays what
    // the driver refused.
    const std::vector<SamplerCount>& SamplerCounts();

    // The driver's shader cache, warmed ahead of the renderer. A program the
    // driver has not compiled before takes it seconds, and the first link of
    // a scene's programs held the main thread for 15 to 20 s with a cold
    // cache (a new editor build is a new program to NVIDIA's cache): the
    // editor drew nothing meanwhile, and a window resized then was not laid
    // out again until it was over. So every program linked here is
    // remembered in a directory (BeginWarmUp's), a file each, and the next
    // process compiles them all as it starts, on a thread of its own with an
    // OpenGL context of its own (the bridge's CreateBackgroundContext, which
    // shares nothing with the window's), into the driver's cache. The
    // renderer draws no world while IsWarmingUp (SceneRenderer::Render, as it
    // waits for its first atmosphere), and links afterwards what the driver
    // already has. A program new since the last process (its shader changed)
    // is compiled where it is linked, as before, and remembered for the next.
    // A file not linked for 30 days is removed.
    //
    // A game's first start on a machine has linked nothing yet, and it had
    // every program to compile where it is linked: 21 s of the 29 s Sands'
    // took to its first picture (2026-12-24, an RTX 5080), its window held
    // all the while. So an export carries the programs the editor drew the
    // game with (FilesOfProgramsInUse, Constants::BundledGlProgramsDir), and
    // a player warms them too, `shippedDirectory`, which it only reads.
    // Their sources are the engine's and the scene's, the same on every
    // machine. A player has nothing to draw meanwhile but its splash, so it
    // compiles several at once, the longest first. An update of a game is
    // another program to the driver's cache, and ships another set: what the
    // one before linked is forgotten then, rather than compiled anew for
    // nothing.
    //
    // With keepsBinaries (the editor), each program is kept as the driver made
    // it too, a file beside its sources, and made from that wherever it is
    // linked or warmed again, by any process of the folder and whatever the
    // build is called: the driver's cache alone left a window's second tab
    // to compile all its first had, 15 to 34 s with an empty scene, 8 to 11
    // since (2026-12-27; GLProgram.cpp's BinaryStore says why). What is left
    // of it is each program's first draws, on the worker. Another driver's
    // binary is not read, and is written over.
    //
    // GL_KHR_parallel_shader_compile was tried first and is not enough on
    // NVIDIA: it answers a program done and does the most of its link when
    // it is first asked, on the thread that asks.
    //
    // Started once a process, on the main thread, after the window is made.
    // Nothing is remembered before it is called, so a process that never
    // draws a scene (a window's shell) neither warms nor writes.
    void BeginWarmUp(const std::string& directory, IGLBridge* bridge,
                     const std::string& shippedDirectory = std::string(), bool keepsBinaries = false);

    // The programs linked here that their owners hold now, and those given
    // back (ReleaseProgram) whose label no owner holds another of, as files
    // of the warm-up's directory: what an export ships. A game just loaded
    // again has given its own back and not linked them yet, and one whose
    // shader has changed since holds the new one under the old one's label.
    struct ProgramFile
    {
        std::string name;
        std::string debugLabel;
        std::string bytes;
    };
    std::vector<ProgramFile> FilesOfProgramsInUse();

    // Called after every program linked (or stage compiled) here, with how
    // long it took: a first start links a game's programs in one frame, some
    // twenty of them for the better part of a minute, and what draws the
    // window meanwhile (the player's splash) can show between two that it is
    // alive. Main thread; it may draw, and puts back what it bound. Null
    // for none.
    void SetLinkListener(std::function<void(double milliseconds)> listener);

    // Whether the worker is still compiling. Does not wait; the renderer
    // stops waiting for it after 60 s, and it stops after the program it is
    // on.
    bool IsWarmingUp();

    // A program wanted while the world is drawn already, compiled into the
    // driver's cache the way the warm-up compiles, on a thread of its own
    // with the context the warm-up leaves, so that LinkProgram of the same
    // label and sources then takes the driver's work and holds no frame for
    // the compile (GroundProgram). One at a time: false, and nothing begun,
    // while another is compiled or the warm-up's thread still runs. Once it
    // has begun, IsCompilingAhead says when to link. CanCompileAhead is
    // false where the warm-up has no context (BeginWarmUp): the caller links
    // where it stands, as every program is there.
    bool CanCompileAhead();
    bool BeginCompileAhead(const char* vertexShaderSource, const char* fragmentShaderSource, const char* debugLabel);
    bool IsCompilingAhead();

    // Stops the worker after the program it is on, waits for it and lets go
    // of its context, and deletes the programs ReleaseProgram kept and the
    // objects GLKeep kept (each released after it is deleted at once): on
    // the main thread,
    // after the game is gone and before the window goes.
    void EndWarmUp();

    // What get_state's game.render.programWarmUp says.
    struct WarmUpState
    {
        bool isAvailable = false;
        int programs = 0;
        int pending = 0;
        int failed = 0;
        // Of the programs warmed so far, those made from a kept binary.
        int fromBinaries = 0;
        // How long it took; so far, while it is under way.
        double seconds = 0.0;
    };
    WarmUpState ReadWarmUp();
}
