#include "Infrastructure/GLProgram.h"
#include "Contexts/Services/LogService.h"
#include "Infrastructure/Bridges/GLBridge.h"
#include "Infrastructure/GLKeep.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace fs = std::filesystem;

namespace
{
    // --- Kept programs (GLProgram::ReleaseProgram) ---

    // Each program linked whole by its key (its label and its stages'
    // sources), the programs released and waiting for a link of the same
    // key, and whether the window's programs have gone (EndWarmUp).
    struct KeptPrograms
    {
        std::unordered_map<GLuint, std::string> keyOfProgram;
        std::unordered_multimap<std::string, GLuint> released;
        bool isClosed = false;
    };

    KeptPrograms& TheKeptPrograms()
    {
        static KeptPrograms kept;
        return kept;
    }

    // A byte no GLSL source holds parts a key's label and stages.
    constexpr char kKeySeparator = '\x01';

    std::string ProgramKey(const char* debugLabel, std::initializer_list<const char*> sources)
    {
        std::string key = debugLabel;
        for (const char* source : sources)
        {
            key += kKeySeparator;
            key += source;
        }
        return key;
    }

    // A released program of this key, taken from the kept ones, or 0.
    GLuint TakeKeptProgram(const std::string& key)
    {
        KeptPrograms& kept = TheKeptPrograms();
        auto found = kept.released.find(key);
        if (found == kept.released.end())
        {
            return 0;
        }
        GLuint program = found->second;
        kept.released.erase(found);
        return program;
    }

    void NoteLinkedWhole(GLuint program, std::string key)
    {
        KeptPrograms& kept = TheKeptPrograms();
        if (!kept.isClosed)
        {
            kept.keyOfProgram[program] = std::move(key);
        }
    }

    // --- The warm-up (GLProgram::BeginWarmUp) ---

    // A program as it is remembered: its stages' sources, and whether they
    // are linked into one (a stage SkinningPass links itself is not).
    struct RememberedProgram
    {
        std::string debugLabel;
        bool isLinked = true;
        std::vector<std::pair<GLenum, std::string>> stages;

        size_t Length() const
        {
            size_t length = 0;
            for (const std::pair<GLenum, std::string>& stage : stages)
            {
                length += stage.second.size();
            }
            return length;
        }
    };

    // The main thread's, but for the atomics, which the worker writes.
    struct WarmUp
    {
        std::string directory;
        // What the application came with, read and never written; empty for
        // none.
        std::string shippedDirectory;
        bool isAvailable = false;
        // Whether the renderer still waits for it (IsWarmingUp).
        bool isWaiting = false;
        IGLBridge* bridge = nullptr;
        // A context and a thread each: the reader, and the compilers it
        // starts once it has read the directory.
        std::vector<void*> contexts;
        int threadCount = 0;
        std::thread reader;
        std::vector<std::thread> compilers;
        std::vector<RememberedProgram> toCompile;
        // How long each took, its compiler's to write.
        std::vector<long long> milliseconds;
        std::atomic<int> nextProgram{0};
        std::atomic<int> compilersRunning{0};
        std::atomic<long long> finishedMilliseconds{0};
        std::atomic<int> programs{0};
        std::atomic<int> warmed{0};
        std::atomic<int> failed{0};
        // Of the warmed, those made from a kept binary (BinaryStore).
        std::atomic<int> fromBinaries{0};
        std::atomic<int> forgotten{0};
        std::atomic<bool> isFinished{false};
        std::atomic<bool> shouldStop{false};
        // The files this process has linked, each written or touched once.
        std::unordered_set<std::string> remembered;
        double seconds = 0.0;
        std::chrono::steady_clock::time_point startedAt;
    };

    WarmUp& TheWarmUp()
    {
        static WarmUp warmUp;
        return warmUp;
    }

    const char* const kRememberedExtension = ".glprogram";
    // In a player's directory: which shipped set its programs were linked
    // beside (ForgetAnotherSet).
    const char* const kShippedSetFile = "shipped-set.txt";
    const char* const kRememberedHeader = "ghost gl program 1";
    constexpr int kForgetAfterDays = 30;
    constexpr double kGiveUpSeconds = 60.0;
    // Compiler threads at most. NVIDIA's driver compiles under a lock of
    // its own that the main thread's swap waits on too: four threads warmed
    // 21 programs in 10 to 11 s instead of 14, and held a frame for up to
    // 2.6 s doing it, where one held none for more than 0.8 s. One, then,
    // and the warm-up is the longer.
    constexpr int kMostCompilers = 1;
    // Of a player with programs it came with, which draws only its splash
    // meanwhile. Sands' 29 took 19 s from nothing on one thread, 14 to 15 on
    // two and 12 on three (2026-12-24), its three large ones begun together:
    // the driver ends each compile under that lock, 1.5 to 3 s of it with a
    // large one, and begun one behind another they waited longer for it.
    // Three seconds pass before the first of them comes to it, by when the
    // splash's card that moves has played (PlayerSplash::IsStill).
    constexpr int kMostCompilersBehindSplash = 3;

    // FNV-1a over everything that makes the program: the same on every run
    // and build, so a file is found again by its name.
    std::string NameFor(const RememberedProgram& program)
    {
        std::uint64_t hash = 14695981039346656037ull;
        auto add = [&hash](const std::string& text)
        {
            for (unsigned char character : text)
            {
                hash ^= character;
                hash *= 1099511628211ull;
            }
            hash ^= 0xFF;
            hash *= 1099511628211ull;
        };
        add(program.debugLabel);
        add(program.isLinked ? "linked" : "alone");
        for (const std::pair<GLenum, std::string>& stage : program.stages)
        {
            add(std::to_string(stage.first));
            add(stage.second);
        }
        std::ostringstream name;
        name << std::hex << hash;
        return name.str() + kRememberedExtension;
    }

    std::string Serialize(const RememberedProgram& program)
    {
        std::string bytes = std::string(kRememberedHeader) + "\n";
        bytes += "label " + program.debugLabel + "\n";
        bytes += std::string("linked ") + (program.isLinked ? "1" : "0") + "\n";
        for (const std::pair<GLenum, std::string>& stage : program.stages)
        {
            bytes += "stage " + std::to_string(stage.first) + " " + std::to_string(stage.second.size()) + "\n";
            bytes += stage.second;
            bytes += "\n";
        }
        return bytes;
    }

    // The line from offset to the next newline, offset moved past it.
    bool ReadLine(const std::string& bytes, size_t& offset, std::string& outLine)
    {
        size_t end = bytes.find('\n', offset);
        if (end == std::string::npos)
        {
            return false;
        }
        outLine = bytes.substr(offset, end - offset);
        offset = end + 1;
        return true;
    }

    bool Deserialize(const std::string& bytes, RememberedProgram& outProgram)
    {
        size_t offset = 0;
        std::string line;
        if (!ReadLine(bytes, offset, line) || line != kRememberedHeader)
        {
            return false;
        }
        if (!ReadLine(bytes, offset, line) || line.rfind("label ", 0) != 0)
        {
            return false;
        }
        outProgram.debugLabel = line.substr(6);
        if (!ReadLine(bytes, offset, line) || line.rfind("linked ", 0) != 0)
        {
            return false;
        }
        outProgram.isLinked = line.substr(7) == "1";
        while (offset < bytes.size())
        {
            if (!ReadLine(bytes, offset, line) || line.rfind("stage ", 0) != 0)
            {
                return false;
            }
            std::istringstream fields(line.substr(6));
            unsigned long stageType = 0;
            size_t length = 0;
            if (!(fields >> stageType >> length) || offset + length + 1 > bytes.size())
            {
                return false;
            }
            outProgram.stages.emplace_back(static_cast<GLenum>(stageType), bytes.substr(offset, length));
            offset += length + 1;
        }
        return !outProgram.stages.empty();
    }

    // Beside it first and renamed over, so another process of the same folder
    // (a window's other tab) reads it whole or not at all.
    void WriteWhole(const fs::path& path, const std::string& bytes)
    {
        std::error_code error;
        fs::create_directories(path.parent_path(), error);
        fs::path temporary = path;
        temporary += ".writing";
        {
            std::ofstream out(temporary, std::ios::binary | std::ios::trunc);
            out << bytes;
            if (!out)
            {
                return;
            }
        }
        fs::rename(temporary, path, error);
        if (error)
        {
            fs::remove(temporary, error);
        }
    }

    // A program linked here, written once to the warm-up's directory for the
    // next process, or touched when it is there already, so that one still
    // linked is not forgotten after kForgetAfterDays. Nothing before
    // BeginWarmUp names the directory.
    void Remember(const RememberedProgram& program)
    {
        WarmUp& warmUp = TheWarmUp();
        if (warmUp.directory.empty())
        {
            return;
        }
        std::string name = NameFor(program);
        if (!warmUp.remembered.insert(name).second)
        {
            return;
        }
        fs::path directory = fs::u8path(warmUp.directory);
        fs::path path = directory / name;
        std::error_code error;
        if (!warmUp.shippedDirectory.empty() && fs::exists(fs::u8path(warmUp.shippedDirectory) / name, error))
        {
            return;
        }
        if (fs::exists(path, error))
        {
            fs::last_write_time(path, fs::file_time_type::clock::now(), error);
            return;
        }
        WriteWhole(path, Serialize(program));
    }

    // --- Binaries (GLProgram::BeginWarmUp) ---

    // Each program as the driver made it (glGetProgramBinary), beside its
    // sources in the warm-up's directory, since the driver's own cache does
    // not reach from one process to another beside it. NVIDIA's gives each
    // process of a program that runs beside others a file of its own, written
    // whole only as the process ends: a window's second tab compiled all its
    // first had, 15 to 20 s of it, the first time there was a second, and a
    // third its own. And with all its files together at their limit (1 GB on
    // the machine this was found on) a new one is left empty, so that every
    // one of them did, every time, and the main thread most of it again.
    //
    // A binary spares the link (the object program's 8 to 16 s are 0.04) and
    // not what the driver does at its first draws (4 s, DrawFromEachLayout),
    // which its cache does keep.
    //
    // Set before the first thread starts and only read from then on.
    struct BinaryStore
    {
        // Empty where none are kept.
        std::string directory;
        // Whose they are: another driver, or another version of it, refuses
        // them or, worse, does not.
        std::string driver;
    };

    BinaryStore& TheBinaryStore()
    {
        static BinaryStore store;
        return store;
    }

    const char* const kBinaryExtension = ".glbinary";
    const char* const kBinaryHeader = "ghost gl binary 1";

    std::uint64_t HashOf(const char* bytes, size_t length)
    {
        std::uint64_t hash = 14695981039346656037ull;
        for (size_t index = 0; index < length; index++)
        {
            hash ^= static_cast<unsigned char>(bytes[index]);
            hash *= 1099511628211ull;
        }
        return hash;
    }

    fs::path BinaryPathFor(const fs::path& rememberedPath)
    {
        fs::path path = rememberedPath;
        return path.replace_extension(kBinaryExtension);
    }

    fs::path BinaryPathFor(const RememberedProgram& program)
    {
        return BinaryPathFor(fs::u8path(TheBinaryStore().directory) / NameFor(program));
    }

    // On the main thread, its context current. GHOST_GL_BINARIES=off keeps
    // none and reads none, to compare.
    void OpenBinaryStore(const std::string& directory)
    {
        const char* setting = std::getenv("GHOST_GL_BINARIES");
        if ((setting != nullptr && std::string(setting) == "off") || glad_glGetProgramBinary == nullptr ||
            glad_glProgramBinary == nullptr || glad_glProgramParameteri == nullptr)
        {
            return;
        }
        GLint formatCount = 0;
        glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &formatCount);
        if (formatCount <= 0)
        {
            return;
        }
        BinaryStore& store = TheBinaryStore();
        for (GLenum name : {GL_VENDOR, GL_RENDERER, GL_VERSION})
        {
            const GLubyte* text = glGetString(name);
            store.driver += (store.driver.empty() ? "" : " | ");
            store.driver += (text != nullptr) ? reinterpret_cast<const char*>(text) : "";
        }
        store.directory = directory;
    }

    // Asked for before a link, of a program whose binary is to be kept.
    void AskForBinary(GLuint program)
    {
        if (!TheBinaryStore().directory.empty())
        {
            glProgramParameteri(program, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        }
    }

    // A program just linked whole, on whichever thread linked it.
    void KeepBinary(const RememberedProgram& remembered, GLuint program)
    {
        const BinaryStore& store = TheBinaryStore();
        if (store.directory.empty())
        {
            return;
        }
        GLint length = 0;
        glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &length);
        if (length <= 0)
        {
            return;
        }
        std::string binary(static_cast<size_t>(length), '\0');
        GLsizei written = 0;
        GLenum format = 0;
        glGetProgramBinary(program, length, &written, &format, &binary[0]);
        if (written <= 0)
        {
            return;
        }
        binary.resize(static_cast<size_t>(written));
        std::ostringstream head;
        head << kBinaryHeader << "\n" << store.driver << "\n"
             << format << " " << binary.size() << " " << HashOf(binary.data(), binary.size()) << "\n";
        WriteWhole(BinaryPathFor(remembered), head.str() + binary);
    }

    // The program its kept binary makes, or 0: none is kept, it is another
    // driver's, its file is not whole, or the driver refuses it. The caller
    // compiles it from its sources then, and keeps the new one over it.
    GLuint MakeFromBinary(const RememberedProgram& remembered)
    {
        const BinaryStore& store = TheBinaryStore();
        if (store.directory.empty() || !remembered.isLinked)
        {
            return 0;
        }
        std::ifstream in(BinaryPathFor(remembered), std::ios::binary);
        if (!in)
        {
            return 0;
        }
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        size_t offset = 0;
        std::string line;
        if (!ReadLine(bytes, offset, line) || line != kBinaryHeader || !ReadLine(bytes, offset, line) ||
            line != store.driver || !ReadLine(bytes, offset, line))
        {
            return 0;
        }
        std::istringstream fields(line);
        GLenum format = 0;
        size_t length = 0;
        std::uint64_t hash = 0;
        if (!(fields >> format >> length >> hash) || length == 0 || bytes.size() - offset != length ||
            HashOf(bytes.data() + offset, length) != hash)
        {
            return 0;
        }
        GLuint program = glCreateProgram();
        glProgramBinary(program, format, bytes.data() + offset, static_cast<GLsizei>(length));
        GLint isLinked = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &isLinked);
        if (isLinked != 0)
        {
            return program;
        }
        glDeleteProgram(program);
        // A format this driver no longer takes is an error of the call's too.
        while (glGetError() != GL_NO_ERROR)
        {
        }
        return 0;
    }

    // The vertex arrays a scene is drawn from, a bit an attribute as
    // MeshAttribute numbers them: a mesh's own, a posed one whose joints tint
    // it, one drawn instanced, and a heightfield's patch with its node's two
    // columns. A layout drawn from
    // that is new is added here.
    constexpr GLuint kMeshLayout = 0x007;
    constexpr GLuint kTintedLayout = 0x107;
    constexpr GLuint kInstancedLayout = 0x1F7;
    constexpr GLuint kHeightfieldLayout = 0x031;

    bool IsSamplerType(GLenum uniformType);

    // A draw the driver had something to compile for, and what the main
    // thread gets after one.
    constexpr long long kLongDrawMilliseconds = 30;
    constexpr int kBreathMilliseconds = 60;

    long long MillisecondsSince(std::chrono::steady_clock::time_point startedAt)
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - startedAt)
            .count();
    }

    // NVIDIA's driver links a vertex stage as if every attribute it reads
    // came from an array, and compiles it again, on the thread that draws,
    // the first time one of them does not: 0.6 s for the shadow map's
    // program and 0.9 s for the object program, each layout, 4.6 s of a
    // game's first picture (2026-12-24; its debug output says "recompiled
    // based on GL state"). So a program is drawn with once, on the worker,
    // from each layout that leaves out some of what it reads: three vertices
    // of nothing, which cover no pixel of the worker's hidden window.
    //
    // A program made from its binary is finished by its first draw, whatever
    // it is drawn from (the object program's took 2.5 to 3.8 s, 2026-12-27,
    // where its link from source takes 9 to 14): so it is drawn with from the
    // layout that gives all it reads as well, which a link has done already.
    // The driver does this under the lock the main thread's calls wait on,
    // where the most of a link is outside it: one such draw begun behind
    // another held the window for all of 6.6 s, so the main thread is given a
    // few frames after each that took long.
    void DrawFromEachLayout(GLuint program, bool isFromBinary)
    {
        GLint attributeCount = 0;
        glGetProgramiv(program, GL_ACTIVE_ATTRIBUTES, &attributeCount);
        GLuint read = 0;
        for (GLint index = 0; index < attributeCount; index++)
        {
            GLchar name[128] = {};
            GLint size = 0;
            GLenum type = 0;
            glGetActiveAttrib(program, static_cast<GLuint>(index), static_cast<GLsizei>(sizeof(name)), nullptr, &size,
                              &type, name);
            const GLint location = glGetAttribLocation(program, name);
            read |= (location >= 0 && location < 32) ? (1u << location) : 0u;
        }
        std::vector<GLuint> layouts;
        // One that reads a node's columns and no more draws heightfields
        // alone (GroundProgram).
        if (read != kHeightfieldLayout)
        {
            for (GLuint layout : {kMeshLayout, kTintedLayout, kInstancedLayout, kHeightfieldLayout})
            {
                const GLuint given = layout & read;
                if (given != read && std::find(layouts.begin(), layouts.end(), given) == layouts.end())
                {
                    layouts.push_back(given);
                }
            }
        }
        if (isFromBinary)
        {
            layouts.push_back(read);
        }
        if (layouts.empty())
        {
            return;
        }

        // Two samplers of different types on one unit are an error to draw
        // with, and every sampler of a new program is on the first.
        glUseProgram(program);
        std::unordered_map<GLenum, GLint> unitOfType;
        GLint uniformCount = 0;
        glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &uniformCount);
        for (GLint index = 0; index < uniformCount; index++)
        {
            GLchar name[128] = {};
            GLint size = 0;
            GLenum type = 0;
            glGetActiveUniform(program, static_cast<GLuint>(index), static_cast<GLsizei>(sizeof(name)), nullptr, &size,
                               &type, name);
            if (!IsSamplerType(type))
            {
                continue;
            }
            const GLint unit = unitOfType.emplace(type, static_cast<GLint>(unitOfType.size())).first->second;
            const std::vector<GLint> units(static_cast<size_t>(size), unit);
            glUniform1iv(glGetUniformLocation(program, name), size, units.data());
        }

        GLuint buffer = 0;
        glGenBuffers(1, &buffer);
        glBindBuffer(GL_ARRAY_BUFFER, buffer);
        const std::vector<float> nothing(3 * 4, 0.0f);
        glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(nothing.size() * sizeof(float)), nothing.data(),
                     GL_STATIC_DRAW);
        for (GLuint layout : layouts)
        {
            GLuint vertexArray = 0;
            glGenVertexArrays(1, &vertexArray);
            glBindVertexArray(vertexArray);
            for (GLuint location = 0; location < 32; location++)
            {
                if ((layout & (1u << location)) != 0)
                {
                    glVertexAttribPointer(location, 4, GL_FLOAT, GL_FALSE, 0, nullptr);
                    glEnableVertexAttribArray(location);
                }
            }
            const std::chrono::steady_clock::time_point begun = std::chrono::steady_clock::now();
            glDrawArrays(GL_TRIANGLES, 0, 3);
            glFinish();
            const bool wasLong = MillisecondsSince(begun) >= kLongDrawMilliseconds;
            glBindVertexArray(0);
            glDeleteVertexArrays(1, &vertexArray);
            if (isFromBinary && wasLong)
            {
                glFinish();
                std::this_thread::sleep_for(std::chrono::milliseconds(kBreathMilliseconds));
            }
        }
        glBindBuffer(GL_ARRAY_BUFFER, 0);
        glDeleteBuffers(1, &buffer);
        glUseProgram(0);
        // What a driver may refuse here is refused nowhere else.
        while (glGetError() != GL_NO_ERROR)
        {
        }
    }

    // Compiled and linked on the worker's context, and asked whether it came
    // out whole: the question is what makes the driver finish it (NVIDIA's
    // leaves the most of a link to its first query), and so what puts it in
    // the driver's cache. Thrown away at once. One whose binary is kept is
    // made from that; one compiled has its binary kept, for the main thread
    // and for every process after this one.
    bool CompileOnWorker(const RememberedProgram& remembered, bool* outIsFromBinary = nullptr)
    {
        const bool isCompute = !remembered.stages.empty() && remembered.stages.front().first == GL_COMPUTE_SHADER;
        if (GLuint made = MakeFromBinary(remembered); made != 0)
        {
            if (!isCompute)
            {
                DrawFromEachLayout(made, true);
            }
            glDeleteProgram(made);
            if (outIsFromBinary != nullptr)
            {
                *outIsFromBinary = true;
            }
            return true;
        }
        std::vector<GLuint> shaders;
        bool isWhole = true;
        for (const std::pair<GLenum, std::string>& stage : remembered.stages)
        {
            GLuint shader = glCreateShader(stage.first);
            const char* source = stage.second.c_str();
            glShaderSource(shader, 1, &source, nullptr);
            glCompileShader(shader);
            GLint isCompiled = 0;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &isCompiled);
            isWhole = isWhole && isCompiled != 0;
            shaders.push_back(shader);
        }
        if (remembered.isLinked && isWhole)
        {
            GLuint program = glCreateProgram();
            for (GLuint shader : shaders)
            {
                glAttachShader(program, shader);
            }
            AskForBinary(program);
            glLinkProgram(program);
            GLint isLinked = 0;
            glGetProgramiv(program, GL_LINK_STATUS, &isLinked);
            isWhole = isLinked != 0;
            if (isWhole)
            {
                KeepBinary(remembered, program);
                if (!isCompute)
                {
                    DrawFromEachLayout(program, false);
                }
            }
            glDeleteProgram(program);
        }
        for (GLuint shader : shaders)
        {
            glDeleteShader(shader);
        }
        return isWhole;
    }

    // A compiler: takes the next program until none is left, on its own
    // context. The last to finish says the warm-up is.
    void RunCompiler(WarmUp* warmUp, void* context)
    {
        warmUp->bridge->MakeBackgroundContextCurrent(context);
        while (!warmUp->shouldStop)
        {
            int index = warmUp->nextProgram++;
            if (index >= static_cast<int>(warmUp->toCompile.size()))
            {
                break;
            }
            const std::chrono::steady_clock::time_point begun = std::chrono::steady_clock::now();
            bool isFromBinary = false;
            const bool isWhole = CompileOnWorker(warmUp->toCompile[static_cast<size_t>(index)], &isFromBinary);
            warmUp->milliseconds[static_cast<size_t>(index)] = MillisecondsSince(begun);
            if (isWhole)
            {
                warmUp->fromBinaries += isFromBinary ? 1 : 0;
                warmUp->warmed++;
            }
            else
            {
                warmUp->failed++;
            }
            // An editor nobody touches sleeps between frames: woken, it shows
            // how far this is, and the world as soon as it may be drawn.
            GLBridge::Wake();
        }
        glFinish();
        warmUp->bridge->MakeBackgroundContextCurrent(nullptr);
        if (--warmUp->compilersRunning == 0)
        {
            warmUp->finishedMilliseconds = MillisecondsSince(warmUp->startedAt);
            warmUp->isFinished = true;
            GLBridge::Wake();
        }
    }

    bool ReadRemembered(const fs::path& path, RememberedProgram& outProgram)
    {
        std::ifstream in(path, std::ios::binary);
        std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        return Deserialize(bytes, outProgram);
    }

    // What a game linked under another set of shipped programs, taken out of
    // its directory: another version's, which this one links none of but
    // those it ships itself.
    void ForgetAnotherSet(const fs::path& directory, const std::set<std::string>& shipped)
    {
        std::string set;
        for (const std::string& name : shipped)
        {
            set += name + "\n";
        }
        std::ifstream in(directory / kShippedSetFile, std::ios::binary);
        std::string setBefore((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        in.close();
        if (set == setBefore)
        {
            return;
        }
        std::error_code error;
        fs::create_directories(directory, error);
        std::vector<fs::path> others;
        for (const fs::directory_entry& entry : fs::directory_iterator(directory, error))
        {
            if (entry.path().extension() == kRememberedExtension)
            {
                others.push_back(entry.path());
            }
        }
        for (const fs::path& other : others)
        {
            fs::remove(other, error);
        }
        std::ofstream out(directory / kShippedSetFile, std::ios::binary | std::ios::trunc);
        out << set;
    }

    // The reader: reads what the application came with and the directory,
    // forgets what was not linked for kForgetAfterDays, and starts a compiler
    // on each context. Touches no state but the atomics, toCompile and the
    // compilers, which no other thread touches until it is joined, and never
    // logs.
    void RunReader(WarmUp* warmUp, std::string directory, std::string shippedDirectory)
    {
        std::error_code error;
        std::set<std::string> shipped;
        if (!shippedDirectory.empty())
        {
            for (const fs::directory_entry& entry : fs::directory_iterator(fs::u8path(shippedDirectory), error))
            {
                RememberedProgram remembered;
                if (entry.path().extension() == kRememberedExtension && ReadRemembered(entry.path(), remembered))
                {
                    shipped.insert(entry.path().filename().string());
                    warmUp->toCompile.push_back(std::move(remembered));
                }
            }
            error.clear();
        }
        if (!shipped.empty())
        {
            ForgetAnotherSet(fs::u8path(directory), shipped);
        }
        const fs::file_time_type forgetBefore =
            fs::file_time_type::clock::now() - std::chrono::hours(24 * kForgetAfterDays);
        for (const fs::directory_entry& entry : fs::directory_iterator(fs::u8path(directory), error))
        {
            if (entry.path().extension() != kRememberedExtension ||
                shipped.count(entry.path().filename().string()) > 0)
            {
                continue;
            }
            std::error_code entryError;
            if (fs::last_write_time(entry.path(), entryError) < forgetBefore && !entryError)
            {
                fs::remove(entry.path(), entryError);
                fs::remove(BinaryPathFor(entry.path()), entryError);
                warmUp->forgotten++;
                continue;
            }
            RememberedProgram remembered;
            if (ReadRemembered(entry.path(), remembered))
            {
                warmUp->toCompile.push_back(std::move(remembered));
            }
        }
        // The longest first, so the large ones are begun together and none
        // is left to a compiler alone at the end. From binaries, one
        // compiler's, the shortest: the window's first frames are drawn
        // beside those, and say what is waited for before a large one holds
        // them.
        const bool isShortestFirst = !TheBinaryStore().directory.empty();
        std::stable_sort(warmUp->toCompile.begin(), warmUp->toCompile.end(),
                         [isShortestFirst](const RememberedProgram& first, const RememberedProgram& second)
                         {
                             return isShortestFirst ? first.Length() < second.Length()
                                                    : first.Length() > second.Length();
                         });
        warmUp->milliseconds.assign(warmUp->toCompile.size(), 0);
        warmUp->programs = static_cast<int>(warmUp->toCompile.size());
        int compilerCount = std::min(static_cast<int>(warmUp->contexts.size()), warmUp->programs.load());
        if (compilerCount == 0)
        {
            warmUp->finishedMilliseconds = MillisecondsSince(warmUp->startedAt);
            warmUp->isFinished = true;
            return;
        }
        warmUp->compilersRunning = compilerCount;
        for (int index = 0; index < compilerCount; index++)
        {
            warmUp->compilers.emplace_back(RunCompiler, warmUp, warmUp->contexts[static_cast<size_t>(index)]);
        }
        for (std::thread& compiler : warmUp->compilers)
        {
            compiler.join();
        }
    }

    // --- Compiled ahead (GLProgram::BeginCompileAhead) ---

    // The main thread's, but for `program` while the worker runs, which is
    // the worker's alone, and the atomics, which it writes.
    struct CompileAhead
    {
        // The first of the warm-up's contexts, kept when it is done.
        void* context = nullptr;
        IGLBridge* bridge = nullptr;
        std::thread worker;
        RememberedProgram program;
        std::atomic<bool> isFinished{false};
        std::atomic<bool> isWhole{false};
        std::chrono::steady_clock::time_point startedAt;
    };

    CompileAhead& TheCompileAhead()
    {
        static CompileAhead ahead;
        return ahead;
    }

    void RunCompileAhead(CompileAhead* ahead)
    {
        ahead->bridge->MakeBackgroundContextCurrent(ahead->context);
        ahead->isWhole = CompileOnWorker(ahead->program);
        glFinish();
        ahead->bridge->MakeBackgroundContextCurrent(nullptr);
        ahead->isFinished = true;
    }

    // Joins the worker once it is done, or, with shouldWait, waits for it,
    // and says how long it took.
    void CollectCompileAhead(CompileAhead& ahead, bool shouldWait)
    {
        if (!ahead.worker.joinable() || (!shouldWait && !ahead.isFinished))
        {
            return;
        }
        ahead.worker.join();
        LogService::Log("[GLProgram] " + ahead.program.debugLabel +
                        (ahead.isWhole ? " compiled ahead in " : " refused by the driver, compiled ahead, after ") +
                        std::to_string(MillisecondsSince(ahead.startedAt)) + " ms.");
        ahead.program = RememberedProgram();
    }

    // Joins the reader once the warm-up is done (it joins its compilers
    // first) and lets go of the contexts but the first, which what is
    // compiled ahead uses from then on; with shouldWait, waits for it
    // (EndWarmUp).
    void CollectWorker(WarmUp& warmUp, bool shouldWait)
    {
        if (!warmUp.reader.joinable() || (!shouldWait && !warmUp.isFinished))
        {
            return;
        }
        warmUp.reader.join();
        for (void* context : warmUp.contexts)
        {
            if (TheCompileAhead().context == nullptr)
            {
                TheCompileAhead().context = context;
                TheCompileAhead().bridge = warmUp.bridge;
                continue;
            }
            warmUp.bridge->DestroyBackgroundContext(context);
        }
        warmUp.contexts.clear();
        warmUp.compilers.clear();
        warmUp.toCompile.clear();
        warmUp.milliseconds.clear();
    }

    // --- Failures and samplers ---

    std::vector<std::string>& FailedLabels()
    {
        static std::vector<std::string> labels;
        return labels;
    }

    // A program is named once however many of its stages fail and however
    // often it is made again: a renderer is made anew with every game loaded.
    void NoteFailure(const char* debugLabel)
    {
        std::vector<std::string>& labels = FailedLabels();
        if (std::find(labels.begin(), labels.end(), debugLabel) == labels.end())
        {
            labels.push_back(debugLabel);
        }
    }

    // A program made again that is whole is a failed one no longer: a game's
    // own program, mended and built again in the same editor, would stand in
    // the list until the editor was started again.
    void ForgetFailure(const char* debugLabel)
    {
        std::vector<std::string>& labels = FailedLabels();
        labels.erase(std::remove(labels.begin(), labels.end(), debugLabel), labels.end());
    }

    bool HasCompiled(GLuint shader)
    {
        GLint compileSucceeded = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &compileSucceeded);
        return compileSucceeded != 0;
    }

    std::vector<GLProgram::SamplerCount>& CountedPrograms()
    {
        static std::vector<GLProgram::SamplerCount> counts;
        return counts;
    }

    // Every sampler type GL 3.3 has: a uniform of one of them reads a
    // texture image unit, whatever kind of texture it is.
    bool IsSamplerType(GLenum uniformType)
    {
        switch (uniformType)
        {
            case GL_SAMPLER_1D:
            case GL_SAMPLER_2D:
            case GL_SAMPLER_3D:
            case GL_SAMPLER_CUBE:
            case GL_SAMPLER_1D_SHADOW:
            case GL_SAMPLER_2D_SHADOW:
            case GL_SAMPLER_1D_ARRAY:
            case GL_SAMPLER_2D_ARRAY:
            case GL_SAMPLER_1D_ARRAY_SHADOW:
            case GL_SAMPLER_2D_ARRAY_SHADOW:
            case GL_SAMPLER_2D_MULTISAMPLE:
            case GL_SAMPLER_2D_MULTISAMPLE_ARRAY:
            case GL_SAMPLER_CUBE_SHADOW:
            case GL_SAMPLER_BUFFER:
            case GL_SAMPLER_2D_RECT:
            case GL_SAMPLER_2D_RECT_SHADOW:
            case GL_INT_SAMPLER_1D:
            case GL_INT_SAMPLER_2D:
            case GL_INT_SAMPLER_3D:
            case GL_INT_SAMPLER_CUBE:
            case GL_INT_SAMPLER_1D_ARRAY:
            case GL_INT_SAMPLER_2D_ARRAY:
            case GL_INT_SAMPLER_2D_MULTISAMPLE:
            case GL_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
            case GL_INT_SAMPLER_BUFFER:
            case GL_INT_SAMPLER_2D_RECT:
            case GL_UNSIGNED_INT_SAMPLER_1D:
            case GL_UNSIGNED_INT_SAMPLER_2D:
            case GL_UNSIGNED_INT_SAMPLER_3D:
            case GL_UNSIGNED_INT_SAMPLER_CUBE:
            case GL_UNSIGNED_INT_SAMPLER_1D_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_2D_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE:
            case GL_UNSIGNED_INT_SAMPLER_2D_MULTISAMPLE_ARRAY:
            case GL_UNSIGNED_INT_SAMPLER_BUFFER:
            case GL_UNSIGNED_INT_SAMPLER_2D_RECT:
                return true;
            default:
                return false;
        }
    }

    // The textures a linked program reads: its active uniforms of a sampler
    // type, an array by its size. One the stages declare and never read is
    // not active, and is not counted.
    int CountSamplers(GLuint program)
    {
        GLint uniformCount = 0;
        glGetProgramiv(program, GL_ACTIVE_UNIFORMS, &uniformCount);
        int samplers = 0;
        for (GLint uniformIndex = 0; uniformIndex < uniformCount; ++uniformIndex)
        {
            // The name is not wanted, but the call has to be handed room for
            // one: it writes as much of it as fits.
            GLchar uniformName[8] = {};
            GLint uniformSize = 0;
            GLenum uniformType = 0;
            glGetActiveUniform(program, static_cast<GLuint>(uniformIndex), static_cast<GLsizei>(sizeof(uniformName)),
                               nullptr, &uniformSize, &uniformType, uniformName);
            if (IsSamplerType(uniformType))
            {
                samplers += static_cast<int>(uniformSize);
            }
        }
        return samplers;
    }

    // Each label once, the last link's count standing: a renderer is made
    // anew with every game loaded.
    void NoteSamplers(const char* debugLabel, int samplers)
    {
        std::vector<GLProgram::SamplerCount>& counts = CountedPrograms();
        for (GLProgram::SamplerCount& counted : counts)
        {
            if (counted.debugLabel == debugLabel)
            {
                counted.samplers = samplers;
                return;
            }
        }
        counts.push_back({debugLabel, samplers});
    }

    // A program the driver refused reads nothing: the count of an earlier
    // link of it would be a program's that is no longer there.
    void ForgetSamplers(const char* debugLabel)
    {
        std::vector<GLProgram::SamplerCount>& counts = CountedPrograms();
        counts.erase(std::remove_if(counts.begin(), counts.end(),
                                    [debugLabel](const GLProgram::SamplerCount& counted)
                                    {
                                        return counted.debugLabel == debugLabel;
                                    }),
                     counts.end());
    }

    // The whole of what the driver says of a stage or a program: a large
    // stage's reasons run to kilobytes, and 512 bytes kept the first few
    // lines of them (seven of forty errors when one was made to fail).
    std::string ShaderInfoLog(GLuint shader)
    {
        GLint length = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &length);
        if (length <= 1)
        {
            return std::string();
        }
        std::string infoLog(static_cast<size_t>(length), '\0');
        GLsizei written = 0;
        glGetShaderInfoLog(shader, length, &written, &infoLog[0]);
        infoLog.resize(static_cast<size_t>(std::max<GLsizei>(written, 0)));
        return infoLog;
    }

    std::string ProgramInfoLog(GLuint program)
    {
        GLint length = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &length);
        if (length <= 1)
        {
            return std::string();
        }
        std::string infoLog(static_cast<size_t>(length), '\0');
        GLsizei written = 0;
        glGetProgramInfoLog(program, length, &written, &infoLog[0]);
        infoLog.resize(static_cast<size_t>(std::max<GLsizei>(written, 0)));
        return infoLog;
    }

    std::function<void(double)>& LinkListener()
    {
        static std::function<void(double)> listener;
        return listener;
    }

    // Tells the listener as a program's making ends, whichever way it does.
    // Not of one made while it is told: it draws with programs of its own.
    class LinkNote
    {
    public:
        LinkNote()
            : startedAt(std::chrono::steady_clock::now())
        {
        }

        ~LinkNote()
        {
            static bool s_isTelling = false;
            if (s_isTelling || !LinkListener())
            {
                return;
            }
            s_isTelling = true;
            LinkListener()(
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - startedAt).count());
            s_isTelling = false;
        }

        LinkNote(const LinkNote&) = delete;
        LinkNote& operator=(const LinkNote&) = delete;

    private:
        std::chrono::steady_clock::time_point startedAt;
    };

    // CompileShader's work, without remembering the stage: LinkProgram
    // remembers its two as one program.
    GLuint CompileStage(GLenum shaderType, const char* shaderSource, const char* debugLabel)
    {
        GLuint shader = glCreateShader(shaderType);
        glShaderSource(shader, 1, &shaderSource, nullptr);
        glCompileShader(shader);

        if (!HasCompiled(shader))
        {
            LogService::Error(std::string("[GLProgram] Shader compile failed (") + debugLabel + "): " +
                              ShaderInfoLog(shader));
            NoteFailure(debugLabel);
        }

        return shader;
    }
}

namespace GLProgram
{
    void SetLinkListener(std::function<void(double)> listener)
    {
        LinkListener() = std::move(listener);
    }

    GLuint CompileShader(GLenum shaderType, const char* shaderSource, const char* debugLabel)
    {
        LinkNote note;
        GLuint shader = CompileStage(shaderType, shaderSource, debugLabel);
        if (HasCompiled(shader))
        {
            RememberedProgram remembered;
            remembered.debugLabel = debugLabel;
            remembered.isLinked = false;
            remembered.stages.emplace_back(shaderType, shaderSource);
            Remember(remembered);
        }
        return shader;
    }

    GLuint LinkProgram(const char* vertexShaderSource, const char* fragmentShaderSource, const char* debugLabel)
    {
        std::string key = ProgramKey(debugLabel, {vertexShaderSource, fragmentShaderSource});
        if (GLuint kept = TakeKeptProgram(key); kept != 0)
        {
            return kept;
        }
        LinkNote note;
        RememberedProgram remembered;
        remembered.debugLabel = debugLabel;
        remembered.stages.emplace_back(GL_VERTEX_SHADER, vertexShaderSource);
        remembered.stages.emplace_back(GL_FRAGMENT_SHADER, fragmentShaderSource);
        GLuint program = MakeFromBinary(remembered);
        const bool isFromBinary = program != 0;
        bool haveStagesCompiled = isFromBinary;
        if (!isFromBinary)
        {
            GLuint vertexShader = CompileStage(GL_VERTEX_SHADER, vertexShaderSource, debugLabel);
            GLuint fragmentShader = CompileStage(GL_FRAGMENT_SHADER, fragmentShaderSource, debugLabel);
            haveStagesCompiled = HasCompiled(vertexShader) && HasCompiled(fragmentShader);

            program = glCreateProgram();
            glAttachShader(program, vertexShader);
            glAttachShader(program, fragmentShader);
            AskForBinary(program);
            glLinkProgram(program);
            glDeleteShader(vertexShader);
            glDeleteShader(fragmentShader);
        }

        GLint linkSucceeded = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &linkSucceeded);
        if (!linkSucceeded)
        {
            LogService::Error(std::string("[GLProgram] Program link failed (") + debugLabel + "): " +
                              ProgramInfoLog(program));
            NoteFailure(debugLabel);
            ForgetSamplers(debugLabel);
        }
        else
        {
            if (haveStagesCompiled)
            {
                // The stages are asked too: were they not, a driver that
                // links a program one of whose stages it refused would have
                // that stage's failure taken out of the list here.
                ForgetFailure(debugLabel);
                Remember(remembered);
                if (!isFromBinary)
                {
                    KeepBinary(remembered, program);
                }
            }
            // A link that succeeds does not say a stage is within the
            // driver's texture units, so the samplers are counted and held
            // to what this driver gives a stage. The count is the two
            // stages' together, which bounds each. Over the bar is an error
            // and no failure: the program is whole here, and a driver that
            // gives a stage no more than this one may refuse it.
            const int samplers = CountSamplers(program);
            NoteSamplers(debugLabel, samplers);
            NoteLinkedWhole(program, std::move(key));
            if (samplers > SamplerLimit())
            {
                LogService::Error(std::string("[GLProgram] ") + debugLabel + " reads " + std::to_string(samplers) +
                                  " textures, its two stages together, more than the " +
                                  std::to_string(SamplerLimit()) +
                                  " this driver gives a stage: it links here and may not on a driver that has no more.");
            }
        }
        return program;
    }

    GLuint LinkProgramOrNone(const char* vertexShaderSource, const char* fragmentShaderSource,
                             const char* debugLabel)
    {
        const GLuint program = LinkProgram(vertexShaderSource, fragmentShaderSource, debugLabel);
        GLint linkSucceeded = 0;
        glGetProgramiv(program, GL_LINK_STATUS, &linkSucceeded);
        if (!linkSucceeded)
        {
            ReleaseProgram(program);
            return 0;
        }
        return program;
    }

    GLuint LinkComputeProgram(const char* computeShaderSource, const char* debugLabel)
    {
        std::string key = ProgramKey(debugLabel, {computeShaderSource});
        if (GLuint kept = TakeKeptProgram(key); kept != 0)
        {
            return kept;
        }
        LinkNote note;
        RememberedProgram remembered;
        remembered.debugLabel = debugLabel;
        remembered.stages.emplace_back(GL_COMPUTE_SHADER, computeShaderSource);
        GLuint program = MakeFromBinary(remembered);
        if (program == 0)
        {
            GLuint computeShader = CompileStage(GL_COMPUTE_SHADER, computeShaderSource, debugLabel);
            if (!HasCompiled(computeShader))
            {
                glDeleteShader(computeShader);
                return 0;
            }
            program = glCreateProgram();
            glAttachShader(program, computeShader);
            AskForBinary(program);
            glLinkProgram(program);
            glDeleteShader(computeShader);
            GLint linkSucceeded = 0;
            glGetProgramiv(program, GL_LINK_STATUS, &linkSucceeded);
            if (!linkSucceeded)
            {
                LogService::Error(std::string("[GLProgram] Program link failed (") + debugLabel + "): " +
                                  ProgramInfoLog(program));
                NoteFailure(debugLabel);
                glDeleteProgram(program);
                return 0;
            }
            KeepBinary(remembered, program);
        }
        ForgetFailure(debugLabel);
        Remember(remembered);
        NoteLinkedWhole(program, std::move(key));
        return program;
    }

    void ReleaseProgram(GLuint program)
    {
        if (program == 0)
        {
            return;
        }
        KeptPrograms& kept = TheKeptPrograms();
        auto found = kept.keyOfProgram.find(program);
        if (found == kept.keyOfProgram.end() || kept.isClosed)
        {
            if (found != kept.keyOfProgram.end())
            {
                kept.keyOfProgram.erase(found);
            }
            glDeleteProgram(program);
            return;
        }
        kept.released.emplace(found->second, program);
    }

    void BeginWarmUp(const std::string& directory, IGLBridge* bridge, const std::string& shippedDirectory,
                     bool keepsBinaries)
    {
        WarmUp& warmUp = TheWarmUp();
        if (!warmUp.directory.empty() || directory.empty() || bridge == nullptr)
        {
            return;
        }
        warmUp.directory = directory;
        std::error_code error;
        if (!shippedDirectory.empty() && fs::is_directory(fs::u8path(shippedDirectory), error))
        {
            warmUp.shippedDirectory = shippedDirectory;
        }
        if (keepsBinaries)
        {
            OpenBinaryStore(directory);
        }
        warmUp.startedAt = std::chrono::steady_clock::now();
        warmUp.bridge = bridge;
        const int mostCompilers = warmUp.shippedDirectory.empty() ? kMostCompilers : kMostCompilersBehindSplash;
        int compilerCount = std::clamp(static_cast<int>(std::thread::hardware_concurrency()) / 2, 1, mostCompilers);
        for (int index = 0; index < compilerCount; index++)
        {
            void* context = bridge->CreateBackgroundContext();
            if (context == nullptr)
            {
                break;
            }
            warmUp.contexts.push_back(context);
        }
        warmUp.threadCount = static_cast<int>(warmUp.contexts.size());
        if (warmUp.contexts.empty())
        {
            LogService::Log("[GLProgram] No second OpenGL context could be made: nothing is warmed ahead, "
                            "and each program is compiled where it is linked.");
            return;
        }
        warmUp.isAvailable = true;
        warmUp.isWaiting = true;
        warmUp.reader = std::thread(RunReader, &warmUp, directory, warmUp.shippedDirectory);
    }

    std::vector<ProgramFile> FilesOfProgramsInUse()
    {
        const KeptPrograms& kept = TheKeptPrograms();
        std::unordered_set<GLuint> released;
        for (const auto& [key, program] : kept.released)
        {
            released.insert(program);
        }
        auto labelOf = [](const std::string& key)
        {
            return key.substr(0, key.find(kKeySeparator));
        };
        std::unordered_set<std::string> labelsInUse;
        for (const auto& [program, key] : kept.keyOfProgram)
        {
            if (released.count(program) == 0)
            {
                labelsInUse.insert(labelOf(key));
            }
        }

        std::vector<ProgramFile> files;
        std::unordered_set<std::string> names;
        for (const auto& [program, key] : kept.keyOfProgram)
        {
            RememberedProgram remembered;
            remembered.debugLabel = labelOf(key);
            if (released.count(program) > 0 && labelsInUse.count(remembered.debugLabel) > 0)
            {
                continue;
            }
            std::vector<std::string> sources;
            for (size_t start = key.find(kKeySeparator); start != std::string::npos;)
            {
                size_t end = key.find(kKeySeparator, start + 1);
                sources.push_back(key.substr(start + 1, (end == std::string::npos) ? end : end - start - 1));
                start = end;
            }
            if (sources.size() == 1)
            {
                remembered.stages.emplace_back(GL_COMPUTE_SHADER, std::move(sources[0]));
            }
            else if (sources.size() == 2)
            {
                remembered.stages.emplace_back(GL_VERTEX_SHADER, std::move(sources[0]));
                remembered.stages.emplace_back(GL_FRAGMENT_SHADER, std::move(sources[1]));
            }
            else
            {
                continue;
            }
            ProgramFile file{NameFor(remembered), remembered.debugLabel, Serialize(remembered)};
            if (names.insert(file.name).second)
            {
                files.push_back(std::move(file));
            }
        }
        return files;
    }

    bool IsWarmingUp()
    {
        WarmUp& warmUp = TheWarmUp();
        std::string longest;
        if (warmUp.isWaiting && warmUp.isFinished && !warmUp.milliseconds.empty())
        {
            const size_t index = static_cast<size_t>(
                std::max_element(warmUp.milliseconds.begin(), warmUp.milliseconds.end()) - warmUp.milliseconds.begin());
            longest = ", the longest " + warmUp.toCompile[index].debugLabel + "'s " +
                      std::to_string(warmUp.milliseconds[index]) + " ms";
        }
        CollectWorker(warmUp, false);
        if (!warmUp.isWaiting)
        {
            return false;
        }
        double elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - warmUp.startedAt).count();
        bool isGivingUp = !warmUp.isFinished && elapsed > kGiveUpSeconds;
        if (!warmUp.isFinished && !isGivingUp)
        {
            return true;
        }
        // Given up on, the worker stops after the program it is on and is
        // joined once it has; the renderer links the rest itself meanwhile.
        if (isGivingUp)
        {
            warmUp.shouldStop = true;
        }
        warmUp.isWaiting = false;
        warmUp.seconds = isGivingUp ? elapsed : static_cast<double>(warmUp.finishedMilliseconds) / 1000.0;
        // A remembered program the driver now refuses is one whose engine
        // changed under it; the program linked in its place is remembered
        // anew, and this one is forgotten in time.
        int forgotten = warmUp.forgotten;
        int failed = warmUp.failed;
        int fromBinaries = warmUp.fromBinaries;
        LogService::Log("[GLProgram] " + std::to_string(warmUp.warmed.load()) + " of " +
                        std::to_string(warmUp.programs.load()) + " program(s)" +
                        (isGivingUp ? " warmed before giving up after " : " warmed in ") +
                        std::to_string(static_cast<int>(warmUp.seconds * 1000.0)) + " ms on " +
                        std::to_string(warmUp.threadCount) + " thread(s)" + longest +
                        (fromBinaries > 0 ? ", " + std::to_string(fromBinaries) + " from kept binaries"
                                          : std::string()) +
                        (failed > 0 ? ", " + std::to_string(failed) + " refused" : std::string()) +
                        (forgotten > 0 ? ", " + std::to_string(forgotten) + " not linked for " +
                                             std::to_string(kForgetAfterDays) + " days forgotten"
                                       : std::string()) +
                        ".");
        return false;
    }

    void EndWarmUp()
    {
        WarmUp& warmUp = TheWarmUp();
        warmUp.shouldStop = true;
        warmUp.isWaiting = false;
        CollectWorker(warmUp, true);
        CompileAhead& ahead = TheCompileAhead();
        CollectCompileAhead(ahead, true);
        if (ahead.context != nullptr)
        {
            ahead.bridge->DestroyBackgroundContext(ahead.context);
            ahead.context = nullptr;
        }

        KeptPrograms& kept = TheKeptPrograms();
        for (const auto& [key, program] : kept.released)
        {
            kept.keyOfProgram.erase(program);
            glDeleteProgram(program);
        }
        kept.released.clear();
        kept.isClosed = true;
        GLKeep::LetGoOfAll();
    }

    bool CanCompileAhead()
    {
        return TheWarmUp().isAvailable;
    }

    bool BeginCompileAhead(const char* vertexShaderSource, const char* fragmentShaderSource, const char* debugLabel)
    {
        CollectWorker(TheWarmUp(), false);
        CompileAhead& ahead = TheCompileAhead();
        if (IsCompilingAhead() || ahead.context == nullptr)
        {
            return false;
        }
        ahead.program.debugLabel = debugLabel;
        ahead.program.stages.emplace_back(GL_VERTEX_SHADER, vertexShaderSource);
        ahead.program.stages.emplace_back(GL_FRAGMENT_SHADER, fragmentShaderSource);
        ahead.isFinished = false;
        ahead.isWhole = false;
        ahead.startedAt = std::chrono::steady_clock::now();
        ahead.worker = std::thread(RunCompileAhead, &ahead);
        return true;
    }

    bool IsCompilingAhead()
    {
        CompileAhead& ahead = TheCompileAhead();
        CollectCompileAhead(ahead, false);
        return ahead.worker.joinable();
    }

    WarmUpState ReadWarmUp()
    {
        const WarmUp& warmUp = TheWarmUp();
        WarmUpState state;
        state.isAvailable = warmUp.isAvailable;
        state.programs = warmUp.programs;
        state.pending = warmUp.isFinished ? 0 : std::max(0, warmUp.programs - warmUp.warmed - warmUp.failed);
        state.failed = warmUp.failed;
        state.fromBinaries = warmUp.fromBinaries;
        const bool isUnderWay = warmUp.isWaiting && !warmUp.isFinished;
        const long long milliseconds =
            isUnderWay ? MillisecondsSince(warmUp.startedAt) : warmUp.finishedMilliseconds.load();
        state.seconds = warmUp.isWaiting ? static_cast<double>(milliseconds) / 1000.0 : warmUp.seconds;
        return state;
    }

    int SamplerLimit()
    {
        static int limit = 0;
        if (limit == 0)
        {
            GLint unitsAStage = 0;
            glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &unitsAStage);
            // Never under the sixteen the specification promises: a context
            // that answers less has answered nothing.
            const int promisedUnits = 16;
            limit = std::max(static_cast<int>(unitsAStage), promisedUnits);
        }
        return limit;
    }

    const std::vector<std::string>& FailedPrograms()
    {
        return FailedLabels();
    }

    const std::vector<SamplerCount>& SamplerCounts()
    {
        return CountedPrograms();
    }
}
