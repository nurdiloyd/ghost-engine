#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Contexts.h"
#include "Contexts/Services/WindowService.h"

#ifdef _WIN32
#include <windows.h>
#include <psapi.h>
#else
#include <sys/resource.h>
#endif

#include <glad/glad.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <vector>

namespace
{
    using Clock = std::chrono::steady_clock;

    // About a second of frames at this machine's 120 Hz: what get_state's
    // numbers are taken over.
    constexpr size_t kRecentFrames = 128;

    // The sections one frame may open, and how deep they may nest. One past
    // either is run as it is, unmeasured.
    constexpr size_t kMostSections = 128;
    constexpr size_t kMostSectionDepth = 12;

    // GPU stamps in flight: the GPU answers a frame or two after it ends.
    constexpr size_t kGpuFrameCount = 6;

    // Outside a measurement, one frame in this many is timed on the GPU.
    constexpr unsigned long long kSparseTimedFrames = 32;

    // A gap this long is not a frame: the window was hidden, or minimised.
    constexpr double kLongestFrameMilliseconds = 1000.0;

    // How long a measurement whose window is over waits for the GPU's last
    // answers before it answers with what it has.
    constexpr double kAnswerWaitMilliseconds = 1000.0;

    // How often the process's CPU time is read outside a measurement.
    constexpr double kProcessSampleMilliseconds = 250.0;

    // A frame the display showed twice at least, at 120, 60 and 30 Hz: half
    // as long again as one of them. A frame's own length is no limit, since
    // vsync puts about half the frames a little over it and half under.
    constexpr double kLateAt120Hz = 1.5 * 1000.0 / 120.0;
    constexpr double kLateAt60Hz = 1.5 * 1000.0 / 60.0;
    constexpr double kLateAt30Hz = 1.5 * 1000.0 / 30.0;

    double MillisecondsBetween(Clock::time_point from, Clock::time_point to)
    {
        return std::chrono::duration<double, std::milli>(to - from).count();
    }

    // The median, 95th percentile (nearest rank), largest and mean of some
    // numbers, and how many there were; null for none.
    nlohmann::json Summarize(std::vector<double> samples)
    {
        if (samples.empty())
        {
            return nlohmann::json();
        }

        std::sort(samples.begin(), samples.end());
        size_t count = samples.size();
        double median = (count % 2 == 1) ? samples[count / 2] : 0.5 * (samples[count / 2 - 1] + samples[count / 2]);
        size_t percentileRank = static_cast<size_t>(std::ceil(0.95 * static_cast<double>(count)));
        double percentile = samples[std::max<size_t>(percentileRank, 1) - 1];
        double sum = 0.0;
        for (double sample : samples)
        {
            sum += sample;
        }
        return {{"median", median},
                {"p95", percentile},
                {"max", samples.back()},
                {"mean", sum / static_cast<double>(count)},
                {"samples", count}};
    }

    int CountOver(const std::vector<double>& samples, double limit)
    {
        return static_cast<int>(std::count_if(samples.begin(), samples.end(), [limit](double sample)
        {
            return sample > limit;
        }));
    }

    // The last kRecentFrames values of one number.
    class RecentSamples
    {
    public:
        void Add(double value)
        {
            samples[nextSample] = value;
            nextSample = (nextSample + 1) % kRecentFrames;
            sampleCount = std::min(sampleCount + 1, kRecentFrames);
        }

        std::vector<double> Values() const
        {
            return std::vector<double>(samples.begin(), samples.begin() + static_cast<long>(sampleCount));
        }

        void Clear()
        {
            nextSample = 0;
            sampleCount = 0;
        }

    private:
        std::array<double, kRecentFrames> samples{};
        size_t nextSample = 0;
        size_t sampleCount = 0;
    };

    // The GL calls counted while a measurement runs.
    struct GlCounts
    {
        long long drawCalls = 0;
        long long uniformCalls = 0;
        long long programsBound = 0;
        long long bufferUploads = 0;
        long long bufferBytes = 0;
        long long textureUploads = 0;
        // What asked the driver for an answer (a glGet, glIsEnabled, a
        // framebuffer's status, a uniform's location) and was not answered
        // by GLStateShadow: with NVIDIA's threaded optimization on, each waits
        // for the driver's own thread to carry out everything queued before
        // it (editor-performance.md M6). Counted by the shadow.
        long long stateReads = 0;
    };

    GlCounts Difference(const GlCounts& later, const GlCounts& earlier)
    {
        GlCounts difference;
        difference.drawCalls = later.drawCalls - earlier.drawCalls;
        difference.uniformCalls = later.uniformCalls - earlier.uniformCalls;
        difference.programsBound = later.programsBound - earlier.programsBound;
        difference.bufferUploads = later.bufferUploads - earlier.bufferUploads;
        difference.bufferBytes = later.bufferBytes - earlier.bufferBytes;
        difference.textureUploads = later.textureUploads - earlier.textureUploads;
        difference.stateReads = later.stateReads - earlier.stateReads;
        return difference;
    }

    void AddTo(GlCounts& total, const GlCounts& counts)
    {
        total.drawCalls += counts.drawCalls;
        total.uniformCalls += counts.uniformCalls;
        total.programsBound += counts.programsBound;
        total.bufferUploads += counts.bufferUploads;
        total.bufferBytes += counts.bufferBytes;
        total.textureUploads += counts.textureUploads;
        total.stateReads += counts.stateReads;
    }

    // Each a mean a frame over `frames`.
    nlohmann::json DescribeCounts(const GlCounts& counts, double frames)
    {
        double divisor = std::max(frames, 1.0);
        return {{"drawCalls", static_cast<double>(counts.drawCalls) / divisor},
                {"uniformCalls", static_cast<double>(counts.uniformCalls) / divisor},
                {"programsBound", static_cast<double>(counts.programsBound) / divisor},
                {"bufferUploads", static_cast<double>(counts.bufferUploads) / divisor},
                {"bufferBytes", static_cast<double>(counts.bufferBytes) / divisor},
                {"textureUploads", static_cast<double>(counts.textureUploads) / divisor},
                {"stateReads", static_cast<double>(counts.stateReads) / divisor}};
    }

    // Every count is the main thread's: only it draws (CLAUDE.md, "Threading
    // contract"), so plain numbers, never atomics, which would cost every
    // call of the thousands a frame makes.
    GlCounts g_glCounts;
    bool g_isCountingGl = false;

    // A section of one frame: its name, how deep it stands, when it began,
    // and, once it has ended, what it took.
    struct SectionMark
    {
        const char* name = "";
        int depth = 0;
        Clock::time_point began;
        double milliseconds = 0.0;
        GlCounts glCounts;
    };

    // A section over the frames, by name: its time a frame (summed over the
    // times it ran in the frame), and what the measurement collects.
    struct SectionStats
    {
        const char* name = "";
        RecentSamples recentMilliseconds;
        // This frame's sum, while it runs.
        double frameMilliseconds = 0.0;
        GlCounts frameGlCounts;
        bool ranThisFrame = false;

        // The measurement's: where it first stood, its times, its GL calls.
        bool isMeasured = false;
        int measuredOrder = 0;
        int measuredDepth = 0;
        const char* measuredParent = nullptr;
        std::vector<double> measuredMilliseconds;
        GlCounts measuredGlCounts;
    };

    // A count over the frames, by name.
    struct CountStats
    {
        RecentSamples recentValues;
        double frameValue = 0.0;
        bool hasValueThisFrame = false;
        std::vector<double> measuredValues;
    };

    // The GPU's stamps of one frame.
    enum GpuStamp
    {
        FrameStart = 0,
        GameBegin,
        GameEnd,
        PresentBegin,
        SwapBegin,
        GpuStampCount
    };

    struct GpuFrame
    {
        bool created = false;
        std::array<GLuint, GpuStampCount> queries{};
        std::array<bool, GpuStampCount> stamped{};
        bool pending = false;
        bool measured = false;
    };

    struct ProcessSample
    {
        Clock::time_point at;
        double cpuMilliseconds = 0.0;
        unsigned long long frame = 0;
    };

    // The process's CPU time over every thread, the driver's included, in
    // milliseconds; -1 where it cannot be read.
    double ReadProcessCpuMilliseconds()
    {
#ifdef _WIN32
        FILETIME creation;
        FILETIME exit;
        FILETIME kernel;
        FILETIME user;
        if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
        {
            return -1.0;
        }
        ULARGE_INTEGER kernelTime;
        kernelTime.LowPart = kernel.dwLowDateTime;
        kernelTime.HighPart = kernel.dwHighDateTime;
        ULARGE_INTEGER userTime;
        userTime.LowPart = user.dwLowDateTime;
        userTime.HighPart = user.dwHighDateTime;
        // FILETIME counts 100 ns.
        return static_cast<double>(kernelTime.QuadPart + userTime.QuadPart) / 10000.0;
#else
        struct rusage usage;
        if (getrusage(RUSAGE_SELF, &usage) != 0)
        {
            return -1.0;
        }
        double user = static_cast<double>(usage.ru_utime.tv_sec) * 1000.0 + usage.ru_utime.tv_usec / 1000.0;
        double system = static_cast<double>(usage.ru_stime.tv_sec) * 1000.0 + usage.ru_stime.tv_usec / 1000.0;
        return user + system;
#endif
    }

    // The calling thread's CPU time in milliseconds; -1 where it is not read.
    // Beside a long frame's work it tells the thread's own work from its
    // waiting or being put aside for other processes (a build's compilers).
    // Windows counts it in the scheduler's ticks (15.6 ms), so it says
    // something only of a frame far longer than one.
    double ReadThreadCpuMilliseconds()
    {
#ifdef _WIN32
        FILETIME creation;
        FILETIME exit;
        FILETIME kernel;
        FILETIME user;
        if (!GetThreadTimes(GetCurrentThread(), &creation, &exit, &kernel, &user))
        {
            return -1.0;
        }
        ULARGE_INTEGER kernelTime;
        kernelTime.LowPart = kernel.dwLowDateTime;
        kernelTime.HighPart = kernel.dwHighDateTime;
        ULARGE_INTEGER userTime;
        userTime.LowPart = user.dwLowDateTime;
        userTime.HighPart = user.dwHighDateTime;
        return static_cast<double>(kernelTime.QuadPart + userTime.QuadPart) / 10000.0;
#else
        return -1.0;
#endif
    }

    // The process's private bytes (Windows' commit charge); null where they
    // are not read.
    nlohmann::json ReadPrivateBytes()
    {
#ifdef _WIN32
        PROCESS_MEMORY_COUNTERS_EX counters;
        if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                                 sizeof(counters)))
        {
            return static_cast<unsigned long long>(counters.PrivateUsage);
        }
#endif
        return nlohmann::json();
    }

    // What measure_frame is collecting.
    struct Measurement
    {
        // Asked for, and begun at the next frame's start, so every frame in
        // the window is whole.
        bool isAsked = false;
        bool running = false;
        double seconds = 0.0;
        bool vsync = true;
        Clock::time_point started;
        double startCpuMilliseconds = 0.0;
        nlohmann::json startPrivateBytes;

        bool windowOver = false;
        Clock::time_point windowEnded;
        double windowMilliseconds = 0.0;
        double endCpuMilliseconds = 0.0;

        int frames = 0;
        std::vector<double> workMilliseconds;
        std::vector<double> presentMilliseconds;
        std::vector<double> swapMilliseconds;
        std::vector<double> intervalMilliseconds;
        std::vector<double> sectionsMilliseconds;
        std::vector<double> outsideMilliseconds;
        std::vector<double> gpuFrameMilliseconds;
        std::vector<double> gpuUiMilliseconds;
        std::vector<double> gpuGameMilliseconds;
        std::vector<double> gpuPresentMilliseconds;
        GlCounts glCounts;
        int sectionsSeen = 0;
        // The window's longest frames by their work, each with its sections
        // of a millisecond or more: what a hitch was spent on
        // (editor-performance.md M4 (4)). The longest kLongestFramesKept.
        std::vector<std::pair<double, nlohmann::json>> longestFrames;
        // Frames whose work alone passed 50 ms, a second's included.
        int framesWorkOver50 = 0;
        // The main thread's CPU time at the last frame's end.
        double lastThreadCpuMilliseconds = -1.0;
        CommandReply reply;
    };

    struct Timing
    {
        bool isEnabledKnown = false;
        bool isEnabled = true;

        // The frame in progress: its sections so far, and the ones still
        // open.
        std::array<SectionMark, kMostSections> marks{};
        size_t markCount = 0;
        std::array<int, kMostSectionDepth> openMarks{};
        size_t openCount = 0;
        size_t unmarkedOpen = 0;
        GlCounts frameStartGlCounts;

        // The last whole frame's sections, in the order they began.
        std::array<SectionMark, kMostSections> lastMarks{};
        size_t lastMarkCount = 0;

        std::vector<SectionStats> sections;
        std::map<std::string, CountStats, std::less<>> counts;

        RecentSamples recentWork;
        RecentSamples recentPresent;
        RecentSamples recentSwap;
        RecentSamples recentInterval;
        RecentSamples recentSections;
        RecentSamples recentOutside;
        RecentSamples recentGpuFrame;
        RecentSamples recentGpuUi;
        RecentSamples recentGpuGame;
        RecentSamples recentGpuPresent;

        unsigned long long frameCount = 0;

        // The GPU's stamps.
        bool gpuChecked = false;
        bool hasTimestamps = false;
        std::array<GpuFrame, kGpuFrameCount> gpuFrames{};
        // The set the frame in progress is stamped in; -1 when none.
        int activeGpuFrame = -1;
        bool gameStampedThisFrame = false;

        std::array<ProcessSample, 8> processSamples{};
        size_t nextProcessSample = 0;
        size_t processSampleCount = 0;
        Clock::time_point lastProcessSample;

        Measurement measurement;
    };

    Timing& State()
    {
        static Timing timing;
        return timing;
    }

    bool IsEnabled(Timing& timing)
    {
        if (!timing.isEnabledKnown)
        {
            const char* setting = std::getenv("GHOST_FRAME_TIMING");
            timing.isEnabled = setting == nullptr || std::strcmp(setting, "off") != 0;
            timing.isEnabledKnown = true;
        }
        return timing.isEnabled;
    }

    SectionStats& StatsOf(Timing& timing, const char* name)
    {
        for (SectionStats& stats : timing.sections)
        {
            if (stats.name == name)
            {
                return stats;
            }
        }
        for (SectionStats& stats : timing.sections)
        {
            if (std::strcmp(stats.name, name) == 0)
            {
                return stats;
            }
        }
        timing.sections.emplace_back();
        timing.sections.back().name = name;
        return timing.sections.back();
    }

    // A section's name as it is reported: a class's without the word the
    // compiler puts before it ("class UIService").
    std::string ReportedName(const char* name)
    {
        std::string reported = name;
        for (const char* prefix : {"class ", "struct "})
        {
            size_t length = std::strlen(prefix);
            if (reported.compare(0, length, prefix) == 0)
            {
                reported.erase(0, length);
            }
        }
        return reported;
    }

    // THE COUNTING FUNCTIONS, put in glad's table in the driver's place for
    // a measurement's window. One per entry point, kept by its index: the
    // driver's own function and what it counts as.
    enum class Counted
    {
        Draw,
        Uniform,
        Program,
        TextureUpload
    };

    template <int Index, typename Function>
    struct Hook
    {
        static inline Function driver = nullptr;
        static inline Counted counted = Counted::Draw;
        static inline bool isInstalled = false;
    };

    void Count(Counted counted)
    {
        switch (counted)
        {
            case Counted::Draw:
                ++g_glCounts.drawCalls;
                break;
            case Counted::Uniform:
                ++g_glCounts.uniformCalls;
                break;
            case Counted::Program:
                ++g_glCounts.programsBound;
                break;
            case Counted::TextureUpload:
                ++g_glCounts.textureUploads;
                break;
        }
    }

    template <int Index, typename Result, typename... Arguments>
    Result APIENTRY CountedCall(Arguments... arguments)
    {
        using Slot = Hook<Index, Result(APIENTRY*)(Arguments...)>;
        if (g_isCountingGl)
        {
            Count(Slot::counted);
        }
        return Slot::driver(arguments...);
    }

    // Puts the counting function in the slot, or the driver's back. A slot
    // someone else has taken since (RenderTiming's counting of the game's
    // draws, which keeps this one as the driver's) is left as it is: the
    // counting function stays in the chain and counts nothing between
    // measurements.
    template <int Index, typename Result, typename... Arguments>
    void SetHook(Result(APIENTRY*& slot)(Arguments...), Counted counted, bool install)
    {
        using Function = Result(APIENTRY*)(Arguments...);
        using Slot = Hook<Index, Function>;
        Function counting = &CountedCall<Index, Result, Arguments...>;
        if (install && !Slot::isInstalled && slot != nullptr)
        {
            Slot::driver = slot;
            Slot::counted = counted;
            slot = counting;
            Slot::isInstalled = true;
        }
        else if (!install && Slot::isInstalled && slot == counting)
        {
            slot = Slot::driver;
            Slot::isInstalled = false;
        }
    }

    // The two buffer uploads, which count their bytes.
    PFNGLBUFFERDATAPROC g_driverBufferData = nullptr;
    PFNGLBUFFERSUBDATAPROC g_driverBufferSubData = nullptr;

    void APIENTRY CountedBufferData(GLenum target, GLsizeiptr size, const void* data, GLenum usage)
    {
        if (g_isCountingGl)
        {
            ++g_glCounts.bufferUploads;
            g_glCounts.bufferBytes += static_cast<long long>(size);
        }
        g_driverBufferData(target, size, data, usage);
    }

    void APIENTRY CountedBufferSubData(GLenum target, GLintptr offset, GLsizeiptr size, const void* data)
    {
        if (g_isCountingGl)
        {
            ++g_glCounts.bufferUploads;
            g_glCounts.bufferBytes += static_cast<long long>(size);
        }
        g_driverBufferSubData(target, offset, size, data);
    }

    void SetBufferHooks(bool install)
    {
        if (install)
        {
            if (g_driverBufferData == nullptr && glad_glBufferData != nullptr)
            {
                g_driverBufferData = glad_glBufferData;
                glad_glBufferData = CountedBufferData;
            }
            if (g_driverBufferSubData == nullptr && glad_glBufferSubData != nullptr)
            {
                g_driverBufferSubData = glad_glBufferSubData;
                glad_glBufferSubData = CountedBufferSubData;
            }
            return;
        }
        if (g_driverBufferData != nullptr && glad_glBufferData == CountedBufferData)
        {
            glad_glBufferData = g_driverBufferData;
            g_driverBufferData = nullptr;
        }
        if (g_driverBufferSubData != nullptr && glad_glBufferSubData == CountedBufferSubData)
        {
            glad_glBufferSubData = g_driverBufferSubData;
            g_driverBufferSubData = nullptr;
        }
    }

    // Every entry point the runtime, the editor and BendGUI draw, set
    // uniforms and upload with (they all call GL through this one table).
    void SetHooks(bool install)
    {
        SetHook<0>(glad_glDrawArrays, Counted::Draw, install);
        SetHook<1>(glad_glDrawElements, Counted::Draw, install);
        SetHook<2>(glad_glDrawArraysInstanced, Counted::Draw, install);
        SetHook<3>(glad_glDrawElementsInstanced, Counted::Draw, install);
        SetHook<4>(glad_glUseProgram, Counted::Program, install);
        SetHook<5>(glad_glUniform1f, Counted::Uniform, install);
        SetHook<6>(glad_glUniform1i, Counted::Uniform, install);
        SetHook<7>(glad_glUniform1ui, Counted::Uniform, install);
        SetHook<8>(glad_glUniform2f, Counted::Uniform, install);
        SetHook<9>(glad_glUniform2i, Counted::Uniform, install);
        SetHook<10>(glad_glUniform3f, Counted::Uniform, install);
        SetHook<11>(glad_glUniform3i, Counted::Uniform, install);
        SetHook<12>(glad_glUniform4f, Counted::Uniform, install);
        SetHook<13>(glad_glUniform1fv, Counted::Uniform, install);
        SetHook<14>(glad_glUniform2fv, Counted::Uniform, install);
        SetHook<15>(glad_glUniform3fv, Counted::Uniform, install);
        SetHook<16>(glad_glUniform4fv, Counted::Uniform, install);
        SetHook<17>(glad_glUniform4uiv, Counted::Uniform, install);
        SetHook<18>(glad_glUniformMatrix2fv, Counted::Uniform, install);
        SetHook<19>(glad_glUniformMatrix3fv, Counted::Uniform, install);
        SetHook<20>(glad_glUniformMatrix4fv, Counted::Uniform, install);
        SetHook<21>(glad_glTexImage2D, Counted::TextureUpload, install);
        SetHook<22>(glad_glTexSubImage2D, Counted::TextureUpload, install);
        SetBufferHooks(install);
    }

    void CheckGpu(Timing& timing)
    {
        if (timing.gpuChecked)
        {
            return;
        }
        timing.gpuChecked = true;
        GLint timestampBits = 0;
        glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &timestampBits);
        timing.hasTimestamps = timestampBits > 0;
    }

    void Stamp(Timing& timing, GpuStamp stamp)
    {
        if (timing.activeGpuFrame < 0)
        {
            return;
        }
        GpuFrame& frame = timing.gpuFrames[timing.activeGpuFrame];
        glQueryCounter(frame.queries[stamp], GL_TIMESTAMP);
        frame.stamped[stamp] = true;
    }

    double StampMilliseconds(const GpuFrame& frame, GpuStamp from, GpuStamp to)
    {
        GLuint64 began = 0;
        GLuint64 ended = 0;
        glGetQueryObjectui64v(frame.queries[from], GL_QUERY_RESULT, &began);
        glGetQueryObjectui64v(frame.queries[to], GL_QUERY_RESULT, &ended);
        return (ended > began) ? static_cast<double>(ended - began) / 1.0e6 : 0.0;
    }

    // Takes every frame's stamps the GPU has answered, without waiting for
    // one it has not.
    void CollectGpu(Timing& timing)
    {
        for (GpuFrame& frame : timing.gpuFrames)
        {
            if (!frame.pending)
            {
                continue;
            }
            GLint available = 0;
            glGetQueryObjectiv(frame.queries[SwapBegin], GL_QUERY_RESULT_AVAILABLE, &available);
            if (available == 0)
            {
                continue;
            }

            double frameMilliseconds = StampMilliseconds(frame, FrameStart, PresentBegin);
            double gameMilliseconds = 0.0;
            if (frame.stamped[GameBegin] && frame.stamped[GameEnd])
            {
                gameMilliseconds = StampMilliseconds(frame, GameBegin, GameEnd);
            }
            double presentMilliseconds = StampMilliseconds(frame, PresentBegin, SwapBegin);
            double uiMilliseconds = std::max(frameMilliseconds - gameMilliseconds, 0.0);

            timing.recentGpuFrame.Add(frameMilliseconds);
            timing.recentGpuUi.Add(uiMilliseconds);
            timing.recentGpuGame.Add(gameMilliseconds);
            timing.recentGpuPresent.Add(presentMilliseconds);
            Measurement& measurement = timing.measurement;
            if (frame.measured && measurement.running)
            {
                measurement.gpuFrameMilliseconds.push_back(frameMilliseconds);
                measurement.gpuUiMilliseconds.push_back(uiMilliseconds);
                measurement.gpuGameMilliseconds.push_back(gameMilliseconds);
                measurement.gpuPresentMilliseconds.push_back(presentMilliseconds);
            }
            frame.pending = false;
            frame.measured = false;
        }
    }

    // Stamps the next frame's start, on the frames timed.
    void BeginGpuFrame(Timing& timing)
    {
        timing.activeGpuFrame = -1;
        timing.gameStampedThisFrame = false;
        if (!timing.hasTimestamps)
        {
            return;
        }
        bool isTimed = timing.measurement.running && !timing.measurement.windowOver;
        if (!isTimed && timing.frameCount % kSparseTimedFrames != 0)
        {
            return;
        }
        for (size_t index = 0; index < kGpuFrameCount; ++index)
        {
            GpuFrame& frame = timing.gpuFrames[index];
            if (frame.pending)
            {
                continue;
            }
            if (!frame.created)
            {
                glGenQueries(static_cast<GLsizei>(frame.queries.size()), frame.queries.data());
                frame.created = true;
            }
            frame.stamped.fill(false);
            timing.activeGpuFrame = static_cast<int>(index);
            break;
        }
        Stamp(timing, FrameStart);
    }

    void SampleProcess(Timing& timing, Clock::time_point now)
    {
        if (timing.processSampleCount > 0 &&
            MillisecondsBetween(timing.lastProcessSample, now) < kProcessSampleMilliseconds)
        {
            return;
        }
        ProcessSample& sample = timing.processSamples[timing.nextProcessSample];
        sample.at = now;
        sample.cpuMilliseconds = ReadProcessCpuMilliseconds();
        sample.frame = timing.frameCount;
        timing.nextProcessSample = (timing.nextProcessSample + 1) % timing.processSamples.size();
        timing.processSampleCount = std::min(timing.processSampleCount + 1, timing.processSamples.size());
        timing.lastProcessSample = now;
    }

    void RestoreVsync()
    {
        WindowService* windowService = Contexts::Get<WindowService>();
        if (windowService == nullptr || !windowService->HasWindow())
        {
            return;
        }
        // The editor's window always waits for the display; a player's as
        // its display settings say (WindowService::ApplyToWindow).
        bool isVsyncOn = !windowService->IsWindowTheGame() || windowService->Display().isVsyncOn;
        windowService->GetBridge()->SetVsync(isVsyncOn);
    }

    void StopCounting()
    {
        g_isCountingGl = false;
        SetHooks(false);
    }

    void ForgetMeasured(Timing& timing)
    {
        for (GpuFrame& frame : timing.gpuFrames)
        {
            frame.measured = false;
        }
        for (SectionStats& stats : timing.sections)
        {
            stats.isMeasured = false;
            stats.measuredMilliseconds.clear();
            stats.measuredGlCounts = GlCounts();
            stats.measuredParent = nullptr;
        }
        for (auto& entry : timing.counts)
        {
            entry.second.measuredValues.clear();
        }
    }

    // Answers a measurement whose window is over once the GPU has answered
    // for every frame of it, or once it has waited long enough.
    void AnswerIfDone(Timing& timing, Clock::time_point now)
    {
        Measurement& measurement = timing.measurement;
        if (!measurement.running || !measurement.windowOver)
        {
            return;
        }
        int unanswered = 0;
        for (const GpuFrame& frame : timing.gpuFrames)
        {
            if (frame.pending && frame.measured)
            {
                ++unanswered;
            }
        }
        if (unanswered > 0 && MillisecondsBetween(measurement.windowEnded, now) < kAnswerWaitMilliseconds)
        {
            return;
        }

        double frames = static_cast<double>(std::max(measurement.frames, 1));
        nlohmann::json data;
        data["seconds"] = measurement.windowMilliseconds / 1000.0;
        data["frames"] = measurement.frames;
        data["vsync"] = measurement.vsync;
        data["enabled"] = timing.isEnabled;
        WindowService* windowService = Contexts::Get<WindowService>();
        if (windowService != nullptr && windowService->HasWindow())
        {
            int windowWidth = 0;
            int windowHeight = 0;
            int framebufferWidth = 0;
            int framebufferHeight = 0;
            windowService->GetBridge()->GetWindowSize(&windowWidth, &windowHeight);
            windowService->GetFramebufferSize(&framebufferWidth, &framebufferHeight);
            data["window"] = {{"width", windowWidth},
                              {"height", windowHeight},
                              {"framebufferWidth", framebufferWidth},
                              {"framebufferHeight", framebufferHeight}};
        }
        data["workMs"] = Summarize(measurement.workMilliseconds);
        data["presentMs"] = Summarize(measurement.presentMilliseconds);
        data["swapMs"] = Summarize(measurement.swapMilliseconds);
        data["intervalMs"] = Summarize(measurement.intervalMilliseconds);
        data["framesOver12_5Ms"] = CountOver(measurement.intervalMilliseconds, kLateAt120Hz);
        data["framesOver25Ms"] = CountOver(measurement.intervalMilliseconds, kLateAt60Hz);
        data["framesOver50Ms"] = CountOver(measurement.intervalMilliseconds, kLateAt30Hz);
        data["sectionsMs"] = Summarize(measurement.sectionsMilliseconds);
        data["outsideSectionsMs"] = Summarize(measurement.outsideMilliseconds);

        nlohmann::json gpu;
        gpu["available"] = timing.hasTimestamps;
        gpu["frameMs"] = Summarize(measurement.gpuFrameMilliseconds);
        gpu["uiMs"] = Summarize(measurement.gpuUiMilliseconds);
        gpu["gameMs"] = Summarize(measurement.gpuGameMilliseconds);
        gpu["presentMs"] = Summarize(measurement.gpuPresentMilliseconds);
        gpu["unanswered"] = unanswered;
        data["gpu"] = gpu;

        nlohmann::json process;
        double cpuMilliseconds = measurement.endCpuMilliseconds - measurement.startCpuMilliseconds;
        if (measurement.startCpuMilliseconds >= 0.0 && measurement.endCpuMilliseconds >= 0.0 &&
            measurement.windowMilliseconds > 0.0)
        {
            process["cpuMsPerFrame"] = cpuMilliseconds / frames;
            process["cpuShareOfOneCore"] = cpuMilliseconds / measurement.windowMilliseconds;
        }
        process["privateBytesBefore"] = measurement.startPrivateBytes;
        process["privateBytesAfter"] = ReadPrivateBytes();
        data["process"] = process;

        data["glCalls"] = DescribeCounts(measurement.glCounts, frames);
        nlohmann::json longestFrames = nlohmann::json::array();
        for (const auto& longest : measurement.longestFrames)
        {
            longestFrames.push_back(longest.second);
        }
        data["longestFrames"] = longestFrames;
        data["framesWorkOver50Ms"] = measurement.framesWorkOver50;

        // The sections in the order the window first met them, each with
        // where it stood then, its time over the frames it ran in, its mean
        // over every frame of the window, and its GL calls a frame.
        std::vector<const SectionStats*> measured;
        for (const SectionStats& stats : timing.sections)
        {
            if (stats.isMeasured)
            {
                measured.push_back(&stats);
            }
        }
        std::sort(measured.begin(), measured.end(), [](const SectionStats* first, const SectionStats* second)
        {
            return first->measuredOrder < second->measuredOrder;
        });
        nlohmann::json sections = nlohmann::json::array();
        for (const SectionStats* stats : measured)
        {
            double sum = 0.0;
            for (double milliseconds : stats->measuredMilliseconds)
            {
                sum += milliseconds;
            }
            nlohmann::json section;
            section["name"] = ReportedName(stats->name);
            section["depth"] = stats->measuredDepth;
            section["parent"] = stats->measuredParent != nullptr ? nlohmann::json(ReportedName(stats->measuredParent))
                                                                 : nlohmann::json();
            section["frames"] = stats->measuredMilliseconds.size();
            section["cpuMs"] = Summarize(stats->measuredMilliseconds);
            section["meanPerFrameMs"] = sum / frames;
            section["glCalls"] = DescribeCounts(stats->measuredGlCounts, frames);
            sections.push_back(section);
        }
        data["sections"] = sections;

        nlohmann::json counts = nlohmann::json::object();
        for (const auto& entry : timing.counts)
        {
            if (!entry.second.measuredValues.empty())
            {
                counts[entry.first] = Summarize(entry.second.measuredValues);
            }
        }
        data["counts"] = counts;

        std::string message = "Measured " + std::to_string(measurement.frames) + " frame(s)";
        if (!measurement.workMilliseconds.empty())
        {
            message += "; work median " + std::to_string(data["workMs"]["median"].get<double>()) + " ms";
        }
        if (!measurement.intervalMilliseconds.empty())
        {
            message += ", interval median " + std::to_string(data["intervalMs"]["median"].get<double>()) + " ms";
        }
        message += ".";

        CommandReply reply = measurement.reply;
        timing.measurement = Measurement();
        ForgetMeasured(timing);
        reply.Succeed(message, data);
    }

    // The frame's sections, once it is over: each one's time added to its
    // name's, and the measurement's share taken.
    void CloseSections(Timing& timing, double& outTopLevelMilliseconds)
    {
        // A section left open is ended with the frame.
        while (timing.openCount > 0 || timing.unmarkedOpen > 0)
        {
            FrameTiming::EndSection();
        }

        outTopLevelMilliseconds = 0.0;
        Measurement& measurement = timing.measurement;
        bool isMeasuring = measurement.running && !measurement.windowOver;
        std::array<const char*, kMostSectionDepth> parents{};
        for (size_t index = 0; index < timing.markCount; ++index)
        {
            const SectionMark& mark = timing.marks[index];
            if (mark.depth == 0)
            {
                outTopLevelMilliseconds += mark.milliseconds;
            }
            parents[static_cast<size_t>(mark.depth)] = mark.name;
            SectionStats& stats = StatsOf(timing, mark.name);
            if (!stats.ranThisFrame)
            {
                stats.ranThisFrame = true;
                stats.frameMilliseconds = 0.0;
                stats.frameGlCounts = GlCounts();
            }
            stats.frameMilliseconds += mark.milliseconds;
            AddTo(stats.frameGlCounts, mark.glCounts);
            if (isMeasuring && !stats.isMeasured)
            {
                stats.isMeasured = true;
                stats.measuredOrder = measurement.sectionsSeen++;
                stats.measuredDepth = mark.depth;
                stats.measuredParent = mark.depth > 0 ? parents[static_cast<size_t>(mark.depth - 1)] : nullptr;
            }
        }
        for (SectionStats& stats : timing.sections)
        {
            if (!stats.ranThisFrame)
            {
                continue;
            }
            stats.ranThisFrame = false;
            stats.recentMilliseconds.Add(stats.frameMilliseconds);
            if (isMeasuring)
            {
                stats.measuredMilliseconds.push_back(stats.frameMilliseconds);
                AddTo(stats.measuredGlCounts, stats.frameGlCounts);
            }
        }
        for (auto& entry : timing.counts)
        {
            CountStats& count = entry.second;
            if (!count.hasValueThisFrame)
            {
                continue;
            }
            count.hasValueThisFrame = false;
            count.recentValues.Add(count.frameValue);
            if (isMeasuring)
            {
                count.measuredValues.push_back(count.frameValue);
            }
            count.frameValue = 0.0;
        }

        timing.lastMarks = timing.marks;
        timing.lastMarkCount = timing.markCount;
        timing.markCount = 0;
        timing.openCount = 0;
        timing.unmarkedOpen = 0;
    }
}

void FrameTiming::BeginSection(const char* name)
{
    Timing& timing = State();
    if (!IsEnabled(timing))
    {
        return;
    }
    if (timing.markCount >= kMostSections || timing.openCount >= kMostSectionDepth)
    {
        ++timing.unmarkedOpen;
        return;
    }

    size_t index = timing.markCount;
    SectionMark& mark = timing.marks[index];
    mark.name = name;
    mark.depth = static_cast<int>(timing.openCount);
    if (g_isCountingGl)
    {
        // Until the section ends this holds where the counts stood.
        mark.glCounts = g_glCounts;
    }
    timing.openMarks[timing.openCount] = static_cast<int>(index);
    ++timing.openCount;
    ++timing.markCount;
    mark.began = Clock::now();
}

void FrameTiming::EndSection()
{
    Timing& timing = State();
    if (!IsEnabled(timing))
    {
        return;
    }
    Clock::time_point now = Clock::now();
    if (timing.unmarkedOpen > 0)
    {
        --timing.unmarkedOpen;
        return;
    }
    if (timing.openCount == 0)
    {
        return;
    }
    --timing.openCount;
    SectionMark& mark = timing.marks[static_cast<size_t>(timing.openMarks[timing.openCount])];
    mark.milliseconds = MillisecondsBetween(mark.began, now);
    mark.glCounts = g_isCountingGl ? Difference(g_glCounts, mark.glCounts) : GlCounts();
}

void FrameTiming::CountStateRead()
{
    if (g_isCountingGl)
    {
        ++g_glCounts.stateReads;
    }
}

void FrameTiming::AddCount(std::string_view name, long long value)
{
    Timing& timing = State();
    if (!IsEnabled(timing))
    {
        return;
    }
    auto found = timing.counts.find(name);
    if (found == timing.counts.end())
    {
        found = timing.counts.emplace(std::string(name), CountStats()).first;
    }
    found->second.frameValue += static_cast<double>(value);
    found->second.hasValueThisFrame = true;
}

void FrameTiming::BeginGameDraw()
{
    Timing& timing = State();
    if (!IsEnabled(timing) || timing.gameStampedThisFrame)
    {
        return;
    }
    timing.gameStampedThisFrame = true;
    Stamp(timing, GameBegin);
}

void FrameTiming::EndGameDraw()
{
    Timing& timing = State();
    if (!IsEnabled(timing))
    {
        return;
    }
    // A second game draw in a frame moves the end: the span runs from the
    // first one's start to the last one's end.
    Stamp(timing, GameEnd);
}

void FrameTiming::BeforePresent()
{
    Timing& timing = State();
    if (!IsEnabled(timing))
    {
        return;
    }
    Stamp(timing, PresentBegin);
}

void FrameTiming::BeforeSwap()
{
    Timing& timing = State();
    if (!IsEnabled(timing))
    {
        return;
    }
    Stamp(timing, SwapBegin);
    if (timing.activeGpuFrame >= 0)
    {
        GpuFrame& frame = timing.gpuFrames[timing.activeGpuFrame];
        if (frame.stamped[FrameStart] && frame.stamped[PresentBegin])
        {
            frame.pending = true;
            frame.measured = timing.measurement.running && !timing.measurement.windowOver;
        }
        timing.activeGpuFrame = -1;
    }
}

void FrameTiming::EndFrame(double workMilliseconds, double presentMilliseconds, double swapMilliseconds,
                           double intervalMilliseconds)
{
    Timing& timing = State();
    bool isEnabled = IsEnabled(timing);
    Clock::time_point now = Clock::now();
    Measurement& measurement = timing.measurement;

    double topLevelMilliseconds = 0.0;
    if (isEnabled)
    {
        CloseSections(timing, topLevelMilliseconds);
    }
    bool isFrame = intervalMilliseconds >= 0.0 && intervalMilliseconds < kLongestFrameMilliseconds;
    if (isFrame)
    {
        timing.recentWork.Add(workMilliseconds);
        timing.recentPresent.Add(presentMilliseconds);
        timing.recentSwap.Add(swapMilliseconds);
        timing.recentInterval.Add(intervalMilliseconds);
        if (isEnabled)
        {
            timing.recentSections.Add(topLevelMilliseconds);
            timing.recentOutside.Add(workMilliseconds - topLevelMilliseconds);
        }
    }

    if (measurement.running && !measurement.windowOver && isFrame)
    {
        ++measurement.frames;
        measurement.workMilliseconds.push_back(workMilliseconds);
        measurement.presentMilliseconds.push_back(presentMilliseconds);
        measurement.swapMilliseconds.push_back(swapMilliseconds);
        measurement.intervalMilliseconds.push_back(intervalMilliseconds);
        if (isEnabled)
        {
            measurement.sectionsMilliseconds.push_back(topLevelMilliseconds);
            measurement.outsideMilliseconds.push_back(workMilliseconds - topLevelMilliseconds);
        }
    }
    // Every frame of the window by its work, one held past a second
    // included (a project's game loading in one frame, which the interval's
    // statistics above leave out as a wait): what a hitch was spent on.
    if (measurement.running && !measurement.windowOver)
    {
        double threadCpuMilliseconds = ReadThreadCpuMilliseconds();
        double frameThreadCpuMilliseconds = -1.0;
        if (threadCpuMilliseconds >= 0.0 && measurement.lastThreadCpuMilliseconds >= 0.0)
        {
            frameThreadCpuMilliseconds = threadCpuMilliseconds - measurement.lastThreadCpuMilliseconds;
        }
        measurement.lastThreadCpuMilliseconds = threadCpuMilliseconds;
        if (workMilliseconds > kLateAt30Hz)
        {
            ++measurement.framesWorkOver50;
        }
        const size_t kLongestFramesKept = 5;
        bool isLonger = measurement.longestFrames.size() < kLongestFramesKept ||
                        workMilliseconds > measurement.longestFrames.back().first;
        if (isEnabled && isLonger)
        {
            nlohmann::json sections = nlohmann::json::array();
            for (size_t index = 0; index < timing.lastMarkCount; ++index)
            {
                const SectionMark& mark = timing.lastMarks[index];
                if (mark.milliseconds >= 1.0)
                {
                    sections.push_back({{"name", mark.name}, {"depth", mark.depth}, {"ms", mark.milliseconds}});
                }
            }
            nlohmann::json frame = {{"frame", measurement.frames},
                                    {"workMs", workMilliseconds},
                                    {"outsideSectionsMs", workMilliseconds - topLevelMilliseconds},
                                    {"intervalMs", intervalMilliseconds},
                                    {"threadCpuMsOverInterval", frameThreadCpuMilliseconds},
                                    {"sections", sections}};
            measurement.longestFrames.emplace_back(workMilliseconds, frame);
            std::sort(measurement.longestFrames.begin(), measurement.longestFrames.end(),
                      [](const std::pair<double, nlohmann::json>& left, const std::pair<double, nlohmann::json>& right)
                      {
                          return left.first > right.first;
                      });
            if (measurement.longestFrames.size() > kLongestFramesKept)
            {
                measurement.longestFrames.pop_back();
            }
        }
    }
    if (measurement.running && !measurement.windowOver &&
        MillisecondsBetween(measurement.started, now) >= measurement.seconds * 1000.0)
    {
        measurement.windowOver = true;
        measurement.windowEnded = now;
        measurement.windowMilliseconds = MillisecondsBetween(measurement.started, now);
        measurement.endCpuMilliseconds = ReadProcessCpuMilliseconds();
        measurement.glCounts = Difference(g_glCounts, measurement.glCounts);
        StopCounting();
        if (!measurement.vsync)
        {
            RestoreVsync();
        }
    }

    ++timing.frameCount;
    SampleProcess(timing, now);

    if (isEnabled)
    {
        CheckGpu(timing);
        CollectGpu(timing);
    }
    AnswerIfDone(timing, now);

    // A measurement asked for begins with the frame that begins now.
    if (measurement.isAsked && !measurement.running)
    {
        measurement.isAsked = false;
        measurement.running = true;
        measurement.started = Clock::now();
        measurement.startCpuMilliseconds = ReadProcessCpuMilliseconds();
        measurement.startPrivateBytes = ReadPrivateBytes();
        ForgetMeasured(timing);
        if (isEnabled)
        {
            SetHooks(true);
            g_isCountingGl = true;
        }
        measurement.glCounts = g_glCounts;
    }

    if (isEnabled)
    {
        timing.frameStartGlCounts = g_glCounts;
        BeginGpuFrame(timing);
    }
}

nlohmann::json FrameTiming::Describe()
{
    Timing& timing = State();
    nlohmann::json described;
    described["enabled"] = IsEnabled(timing);
    described["measuring"] = timing.measurement.running || timing.measurement.isAsked;
    described["workMs"] = Summarize(timing.recentWork.Values());
    described["presentMs"] = Summarize(timing.recentPresent.Values());
    described["swapMs"] = Summarize(timing.recentSwap.Values());
    std::vector<double> intervals = timing.recentInterval.Values();
    described["intervalMs"] = Summarize(intervals);
    described["framesOver12_5Ms"] = CountOver(intervals, kLateAt120Hz);
    described["framesOver25Ms"] = CountOver(intervals, kLateAt60Hz);
    described["framesOver50Ms"] = CountOver(intervals, kLateAt30Hz);
    described["sectionsMs"] = Summarize(timing.recentSections.Values());
    described["outsideSectionsMs"] = Summarize(timing.recentOutside.Values());

    nlohmann::json gpu;
    gpu["available"] = timing.hasTimestamps;
    gpu["frameMs"] = Summarize(timing.recentGpuFrame.Values());
    gpu["uiMs"] = Summarize(timing.recentGpuUi.Values());
    gpu["gameMs"] = Summarize(timing.recentGpuGame.Values());
    gpu["presentMs"] = Summarize(timing.recentGpuPresent.Values());
    described["gpu"] = gpu;

    // The process over the samples kept, about two seconds, and now.
    nlohmann::json process;
    if (timing.processSampleCount > 0)
    {
        size_t oldestIndex = (timing.processSampleCount < timing.processSamples.size()) ? 0 : timing.nextProcessSample;
        const ProcessSample& oldest = timing.processSamples[oldestIndex];
        Clock::time_point now = Clock::now();
        double cpuNow = ReadProcessCpuMilliseconds();
        double wall = MillisecondsBetween(oldest.at, now);
        unsigned long long frames = timing.frameCount - oldest.frame;
        if (cpuNow >= 0.0 && oldest.cpuMilliseconds >= 0.0 && wall > 0.0)
        {
            double cpu = cpuNow - oldest.cpuMilliseconds;
            process["cpuShareOfOneCore"] = cpu / wall;
            process["cpuMsPerFrame"] = frames > 0 ? nlohmann::json(cpu / static_cast<double>(frames))
                                                  : nlohmann::json();
            process["overSeconds"] = wall / 1000.0;
        }
    }
    process["privateBytes"] = ReadPrivateBytes();
    described["process"] = process;

    // The last frame's sections in the order they began, each with its
    // depth and its time a frame over the frames it last ran in.
    nlohmann::json sections = nlohmann::json::array();
    for (size_t index = 0; index < timing.lastMarkCount; ++index)
    {
        const SectionMark& mark = timing.lastMarks[index];
        SectionStats& stats = StatsOf(timing, mark.name);
        sections.push_back({{"name", ReportedName(mark.name)},
                            {"depth", mark.depth},
                            {"lastMs", mark.milliseconds},
                            {"cpuMs", Summarize(stats.recentMilliseconds.Values())}});
    }
    described["sections"] = sections;

    nlohmann::json counts = nlohmann::json::object();
    for (const auto& entry : timing.counts)
    {
        counts[entry.first] = Summarize(entry.second.recentValues.Values());
    }
    described["counts"] = counts;
    return described;
}

bool FrameTiming::StartMeasurement(double seconds, bool vsync, CommandReply reply, std::string& outReason)
{
    Timing& timing = State();
    if (timing.measurement.running || timing.measurement.isAsked)
    {
        outReason = "A measurement is already running.";
        return false;
    }

    timing.measurement = Measurement();
    timing.measurement.isAsked = true;
    timing.measurement.seconds = seconds;
    timing.measurement.vsync = vsync;
    timing.measurement.reply = reply;
    if (!vsync)
    {
        WindowService* windowService = Contexts::Get<WindowService>();
        if (windowService != nullptr && windowService->HasWindow())
        {
            windowService->GetBridge()->SetVsync(false);
        }
    }
    return true;
}

void FrameTiming::CancelMeasurement(const std::string& why)
{
    Timing& timing = State();
    Measurement& measurement = timing.measurement;
    if (!measurement.running && !measurement.isAsked)
    {
        return;
    }
    bool restoresVsync = !measurement.vsync && !measurement.windowOver;
    CommandReply reply = measurement.reply;
    StopCounting();
    timing.measurement = Measurement();
    ForgetMeasured(timing);
    if (restoresVsync)
    {
        RestoreVsync();
    }
    reply.Fail(why);
}

void FrameTiming::Release()
{
    CancelMeasurement("The application is closing.");
    Timing& timing = State();
    for (GpuFrame& frame : timing.gpuFrames)
    {
        if (frame.created)
        {
            glDeleteQueries(static_cast<GLsizei>(frame.queries.size()), frame.queries.data());
            frame.created = false;
        }
        frame.pending = false;
    }
    timing.activeGpuFrame = -1;
    timing.gpuChecked = false;
}

long long FrameTiming::SteadyNanoseconds()
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

double FrameTiming::MillisecondsSince(long long steadyNanoseconds)
{
    return static_cast<double>(SteadyNanoseconds() - steadyNanoseconds) / 1.0e6;
}
