#include "Contexts/Game/RenderTiming.h"
#include "Contexts/Game/WorldConstants.h"
#include "Contexts/Services/FrameTiming.h"
#include <glad/glad.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <vector>

namespace
{
    using Clock = std::chrono::steady_clock;

    // A second of frames at 60 Hz: what get_state's numbers are taken over.
    constexpr size_t kRecentFrames = 60;

    // Queries in flight. The GPU answers one a frame or two after it ends, so
    // four never run out; when they do, that frame's GPU time is not taken
    // rather than waited for.
    constexpr size_t kQueryCount = 4;

    // Outside a measurement that times the GPU, one frame in this many is
    // timed. Apple's GL hands the GPU the frame's work so far when a query
    // ends and waits for room in its queue, so the CPU and the GPU stop
    // working at once: timing every frame cost Sands' P3 frame about 2 ms
    // (median 16.3 against 14.2 ms, sands-engine.md E19c).
    constexpr long long kSparseTimedFrames = 32;

    // The passes one frame may name (RenderTiming::BeginPass), parts
    // included, and how deep they may nest. One past either is drawn as it
    // is, uncounted.
    constexpr size_t kMostPasses = 48;
    constexpr size_t kMostPassDepth = 8;

    // A gap this long between two draws is not a frame: the project was
    // closed, or nothing was drawn for a while.
    constexpr double kLongestFrameMilliseconds = 1000.0;

    // A frame longer than two of a 60 Hz display's: one the display showed
    // twice at least.
    constexpr double kMissedFrameMilliseconds = 2.0 * 1000.0 / 60.0;

    // Past this the world's physics stops keeping up and game time slows: the
    // substeps one frame may take, at the fixed step.
    constexpr double kPhysicsLimitMilliseconds = World::MaxSubstepsPerFrame * World::FixedTimestep * 1000.0;

    // How long a measurement whose window is over waits for the GPU's last
    // answers before it answers with what it has.
    constexpr double kAnswerWaitMilliseconds = 1000.0;

    double MillisecondsBetween(Clock::time_point from, Clock::time_point to)
    {
        return std::chrono::duration<double, std::milli>(to - from).count();
    }

    // The median, 95th percentile (nearest rank), largest and mean of some
    // milliseconds, and how many there were; null for none.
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

    // The last kRecentFrames samples of one number.
    class RecentSamples
    {
    public:
        void Add(double milliseconds)
        {
            samples[nextSample] = milliseconds;
            nextSample = (nextSample + 1) % kRecentFrames;
            sampleCount = std::min(sampleCount + 1, kRecentFrames);
        }

        std::vector<double> Values() const
        {
            return std::vector<double>(samples.begin(), samples.begin() + static_cast<long>(sampleCount));
        }

    private:
        std::array<double, kRecentFrames> samples{};
        size_t nextSample = 0;
        size_t sampleCount = 0;
    };

    // One pass of one frame: its name, how deep it stands, and what was
    // handed to the GPU inside it.
    struct PassMark
    {
        const char* name = "";
        int depth = 0;
        long long drawCalls = 0;
        long long vertices = 0;
        // Its time on the CPU, from its BeginPass to its EndPass: what the
        // draw's own CPU (cpuMs) spent inside it, its parts' included.
        Clock::time_point cpuBegan{};
        double cpuMilliseconds = 0.0;
    };

    struct Query
    {
        GLuint name = 0;
        bool pending = false;
        // Begun in a measurement's window, so its answer is the measurement's.
        bool measured = false;

        // The frame's passes as it drew them, and a timestamp at each end of
        // each: stamps[2 * pass] where it began, the next where it ended.
        std::array<PassMark, kMostPasses> marks{};
        size_t markCount = 0;
        bool hasStamps = false;
        bool stampsCreated = false;
        std::array<GLuint, kMostPasses * 2> stamps{};
    };

    // A pass over the frames: its GPU times, and its CPU times.
    struct PassStats
    {
        const char* name = "";
        RecentSamples recentGpu;
        std::vector<double> measuredGpu;
        RecentSamples recentCpu;
        std::vector<double> measuredCpu;
    };

    struct TargetRect
    {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
    };

    nlohmann::json DescribeRect(const TargetRect& rect)
    {
        return {{"x", rect.x}, {"y", rect.y}, {"width", rect.width}, {"height", rect.height}};
    }

    // What measure_render is collecting.
    struct Measurement
    {
        bool running = false;
        bool finish = false;
        double seconds = 0.0;
        Clock::time_point started;

        bool windowOver = false;
        Clock::time_point windowEnded;
        double windowMilliseconds = 0.0;

        // Every frame of the window timed on the GPU, or none of them.
        bool timesGpu = true;
        bool previousFrameMeasured = false;
        int frames = 0;
        std::vector<double> gpuMilliseconds;
        std::vector<double> cpuMilliseconds;
        // Of each frame's cpuMilliseconds, what no outermost pass held.
        std::vector<double> cpuOutsidePassesMilliseconds;
        std::vector<double> frameMilliseconds;
        TargetRect target;
        CommandReply reply;

        // The last frame of the window: its passes, and what it drew in all.
        std::array<PassMark, kMostPasses> marks{};
        size_t markCount = 0;
        long long drawCalls = 0;
        long long vertices = 0;
    };

    struct Timing
    {
        bool queriesCreated = false;
        std::array<Query, kQueryCount> queries{};
        // The query the draw in progress is timed by; -1 when none is.
        int activeQuery = -1;
        bool measuringThisFrame = false;
        // Draws begun, which say the frames timed outside a measurement.
        long long drawsBegun = 0;

        Clock::time_point drawStart;
        Clock::time_point previousDrawStart;
        bool hasPreviousDraw = false;
        TargetRect target;

        RecentSamples recentGpu;
        RecentSamples recentCpu;
        RecentSamples recentCpuOutsidePasses;
        RecentSamples recentFrame;

        // True between BeginGameDraw and EndGameDraw: when a pass is counted.
        bool isDrawing = false;
        // Whether this driver keeps a GL_TIMESTAMP (a Mac's OpenGL gives it
        // no bits), asked once.
        bool hasTimestamps = false;
        // Whether the draw calls are counted yet (CountDraws).
        bool countsDraws = false;
        // Every draw call and vertex handed to the GPU inside a game's draw,
        // since the application started.
        long long drawCalls = 0;
        long long vertices = 0;
        long long frameStartDrawCalls = 0;
        long long frameStartVertices = 0;

        // The frame in progress: its passes so far, and the ones still open.
        std::array<PassMark, kMostPasses> marks{};
        size_t markCount = 0;
        std::array<int, kMostPassDepth> openMarks{};
        size_t openCount = 0;
        // Passes begun past either limit, to be ended without a mark.
        size_t unmarkedOpen = 0;

        // The last whole frame: its passes, and what it drew in all.
        std::array<PassMark, kMostPasses> lastMarks{};
        size_t lastMarkCount = 0;
        long long lastDrawCalls = 0;
        long long lastVertices = 0;

        std::vector<PassStats> passes;

        Measurement measurement;
    };

    Timing& State()
    {
        static Timing timing;
        return timing;
    }

    PassStats& StatsOf(Timing& timing, const char* name)
    {
        for (PassStats& stats : timing.passes)
        {
            if (stats.name == name || std::strcmp(stats.name, name) == 0)
            {
                return stats;
            }
        }
        timing.passes.emplace_back();
        timing.passes.back().name = name;
        return timing.passes.back();
    }

    // The driver's own draw calls, kept while the counting ones stand in
    // their place (CountDraws).
    PFNGLDRAWARRAYSPROC g_drawArrays = nullptr;
    PFNGLDRAWELEMENTSPROC g_drawElements = nullptr;
    PFNGLDRAWARRAYSINSTANCEDPROC g_drawArraysInstanced = nullptr;
    PFNGLDRAWELEMENTSINSTANCEDPROC g_drawElementsInstanced = nullptr;

    void NoteDraw(GLsizei count, GLsizei copies)
    {
        Timing& timing = State();
        if (!timing.isDrawing)
        {
            return;
        }
        ++timing.drawCalls;
        timing.vertices += static_cast<long long>(std::max<GLsizei>(count, 0)) *
                           static_cast<long long>(std::max<GLsizei>(copies, 0));
    }

    void APIENTRY CountedDrawArrays(GLenum mode, GLint first, GLsizei count)
    {
        NoteDraw(count, 1);
        g_drawArrays(mode, first, count);
    }

    void APIENTRY CountedDrawElements(GLenum mode, GLsizei count, GLenum type, const void* indices)
    {
        NoteDraw(count, 1);
        g_drawElements(mode, count, type, indices);
    }

    void APIENTRY CountedDrawArraysInstanced(GLenum mode, GLint first, GLsizei count, GLsizei copies)
    {
        NoteDraw(count, copies);
        g_drawArraysInstanced(mode, first, count, copies);
    }

    void APIENTRY CountedDrawElementsInstanced(GLenum mode, GLsizei count, GLenum type, const void* indices,
                                               GLsizei copies)
    {
        NoteDraw(count, copies);
        g_drawElementsInstanced(mode, count, type, indices, copies);
    }

    // Counts every draw call the runtime makes from now on. glad calls GL
    // through pointers it filled when the context was made, so a counting
    // function put in a pointer's place sees every call of every renderer,
    // with none of them changed: the four calls the runtime draws with.
    void CountDraws(Timing& timing)
    {
        if (timing.countsDraws)
        {
            return;
        }
        g_drawArrays = glad_glDrawArrays;
        g_drawElements = glad_glDrawElements;
        g_drawArraysInstanced = glad_glDrawArraysInstanced;
        g_drawElementsInstanced = glad_glDrawElementsInstanced;
        glad_glDrawArrays = CountedDrawArrays;
        glad_glDrawElements = CountedDrawElements;
        glad_glDrawArraysInstanced = CountedDrawArraysInstanced;
        glad_glDrawElementsInstanced = CountedDrawElementsInstanced;
        timing.countsDraws = true;
    }

    // Takes a frame's passes' times once the GPU has stamped the last of
    // them; a frame whose stamps are not all in is left without, never
    // waited for.
    void CollectPasses(Timing& timing, Query& query)
    {
        if (!query.hasStamps || query.markCount == 0)
        {
            return;
        }

        GLint lastAvailable = 0;
        glGetQueryObjectiv(query.stamps[2 * (query.markCount - 1) + 1], GL_QUERY_RESULT_AVAILABLE, &lastAvailable);
        if (lastAvailable == 0)
        {
            return;
        }

        for (size_t index = 0; index < query.markCount; ++index)
        {
            GLuint64 began = 0;
            GLuint64 ended = 0;
            glGetQueryObjectui64v(query.stamps[2 * index], GL_QUERY_RESULT, &began);
            glGetQueryObjectui64v(query.stamps[2 * index + 1], GL_QUERY_RESULT, &ended);
            double milliseconds = (ended > began) ? static_cast<double>(ended - began) / 1.0e6 : 0.0;
            PassStats& stats = StatsOf(timing, query.marks[index].name);
            stats.recentGpu.Add(milliseconds);
            if (query.measured && timing.measurement.running)
            {
                stats.measuredGpu.push_back(milliseconds);
            }
        }
    }

    // A frame's passes as get_state and measure_render tell them: in the
    // order drawn, each with its depth, what it drew, and its GPU times
    // (`measured`: the measurement's, else the last frames timed).
    nlohmann::json DescribePasses(Timing& timing, const std::array<PassMark, kMostPasses>& marks, size_t markCount,
                                  bool measured)
    {
        nlohmann::json passes = nlohmann::json::array();
        for (size_t index = 0; index < markCount; ++index)
        {
            const PassMark& mark = marks[index];
            PassStats& stats = StatsOf(timing, mark.name);
            passes.push_back({{"name", mark.name},
                              {"depth", mark.depth},
                              {"drawCalls", mark.drawCalls},
                              {"vertices", mark.vertices},
                              {"gpuMs", Summarize(measured ? stats.measuredGpu : stats.recentGpu.Values())},
                              {"cpuMs", Summarize(measured ? stats.measuredCpu : stats.recentCpu.Values())}});
        }
        return passes;
    }

    // Takes every answer the GPU has given since the last frame, without
    // waiting for one it has not.
    void CollectAnswers(Timing& timing)
    {
        for (Query& query : timing.queries)
        {
            if (!query.pending)
            {
                continue;
            }

            GLint available = 0;
            glGetQueryObjectiv(query.name, GL_QUERY_RESULT_AVAILABLE, &available);
            if (available == 0)
            {
                continue;
            }

            GLuint64 nanoseconds = 0;
            glGetQueryObjectui64v(query.name, GL_QUERY_RESULT, &nanoseconds);
            double milliseconds = static_cast<double>(nanoseconds) / 1.0e6;
            timing.recentGpu.Add(milliseconds);
            if (query.measured && timing.measurement.running)
            {
                timing.measurement.gpuMilliseconds.push_back(milliseconds);
            }
            CollectPasses(timing, query);
            query.pending = false;
            query.measured = false;
        }
    }

    int CountOver(const std::vector<double>& samples, double limit)
    {
        return static_cast<int>(std::count_if(samples.begin(), samples.end(), [limit](double sample)
        {
            return sample > limit;
        }));
    }

    void ForgetMeasuredQueries(Timing& timing)
    {
        for (Query& query : timing.queries)
        {
            query.measured = false;
        }
    }

    // Answers a measurement whose window is over once the GPU has answered for
    // every frame in it, or once it has waited long enough.
    void AnswerIfDone(Timing& timing, Clock::time_point now)
    {
        Measurement& measurement = timing.measurement;
        if (!measurement.running || !measurement.windowOver)
        {
            return;
        }

        int unanswered = 0;
        for (const Query& query : timing.queries)
        {
            if (query.pending && query.measured)
            {
                ++unanswered;
            }
        }
        if (unanswered > 0 && MillisecondsBetween(measurement.windowEnded, now) < kAnswerWaitMilliseconds)
        {
            return;
        }

        nlohmann::json data;
        data["seconds"] = measurement.windowMilliseconds / 1000.0;
        data["frames"] = measurement.frames;
        data["finish"] = measurement.finish;
        data["gpu"] = measurement.timesGpu;
        data["target"] = DescribeRect(measurement.target);
        data["gpuMs"] = Summarize(measurement.gpuMilliseconds);
        data["cpuMs"] = Summarize(measurement.cpuMilliseconds);
        data["cpuOutsidePassesMs"] = Summarize(measurement.cpuOutsidePassesMilliseconds);
        data["frameMs"] = Summarize(measurement.frameMilliseconds);
        data["framesOver33Ms"] = CountOver(measurement.frameMilliseconds, kMissedFrameMilliseconds);
        data["framesOver83Ms"] = CountOver(measurement.frameMilliseconds, kPhysicsLimitMilliseconds);
        data["unansweredGpuQueries"] = unanswered;
        // The window's last frame, pass by pass (graphics-quality.md M0):
        // what each drew in it, and each one's GPU time over the window.
        data["passes"] = DescribePasses(timing, measurement.marks, measurement.markCount, true);
        data["drawCalls"] = measurement.drawCalls;
        data["vertices"] = measurement.vertices;
        data["passTimes"] = timing.hasTimestamps;

        std::string message = "Measured " + std::to_string(measurement.frames) + " frame(s)";
        if (!measurement.gpuMilliseconds.empty())
        {
            message += "; GPU median " + std::to_string(data["gpuMs"]["median"].get<double>()) + " ms";
        }
        if (!measurement.frameMilliseconds.empty())
        {
            message += ", frame interval median " + std::to_string(data["frameMs"]["median"].get<double>()) + " ms";
        }
        message += ".";

        CommandReply reply = measurement.reply;
        measurement = Measurement();
        ForgetMeasuredQueries(timing);
        reply.Succeed(message, data);
    }
}

void RenderTiming::BeginPass(const char* name)
{
    if (GLAD_GL_KHR_debug != 0)
    {
        glPushDebugGroup(GL_DEBUG_SOURCE_APPLICATION, 0, -1, name);
    }

    Timing& timing = State();
    if (!timing.isDrawing)
    {
        return;
    }
    if (timing.markCount >= kMostPasses || timing.openCount >= kMostPassDepth)
    {
        ++timing.unmarkedOpen;
        return;
    }

    size_t index = timing.markCount;
    PassMark& mark = timing.marks[index];
    mark.name = name;
    mark.depth = static_cast<int>(timing.openCount);
    // Until the pass ends these hold where the counts stood when it began.
    mark.drawCalls = timing.drawCalls;
    mark.vertices = timing.vertices;
    mark.cpuBegan = Clock::now();
    mark.cpuMilliseconds = 0.0;
    timing.openMarks[timing.openCount] = static_cast<int>(index);
    ++timing.openCount;
    ++timing.markCount;

    if (timing.activeQuery >= 0 && timing.queries[timing.activeQuery].hasStamps)
    {
        glQueryCounter(timing.queries[timing.activeQuery].stamps[2 * index], GL_TIMESTAMP);
    }
}

void RenderTiming::EndPass()
{
    Timing& timing = State();
    if (timing.isDrawing)
    {
        if (timing.unmarkedOpen > 0)
        {
            --timing.unmarkedOpen;
        }
        else if (timing.openCount > 0)
        {
            --timing.openCount;
            size_t index = static_cast<size_t>(timing.openMarks[timing.openCount]);
            PassMark& mark = timing.marks[index];
            mark.drawCalls = timing.drawCalls - mark.drawCalls;
            mark.vertices = timing.vertices - mark.vertices;
            mark.cpuMilliseconds = MillisecondsBetween(mark.cpuBegan, Clock::now());
            if (timing.activeQuery >= 0 && timing.queries[timing.activeQuery].hasStamps)
            {
                glQueryCounter(timing.queries[timing.activeQuery].stamps[2 * index + 1], GL_TIMESTAMP);
            }
        }
    }

    if (GLAD_GL_KHR_debug != 0)
    {
        glPopDebugGroup();
    }
}

void RenderTiming::BeginGameDraw(int x, int y, int width, int height)
{
    Timing& timing = State();
    if (!timing.queriesCreated)
    {
        GLuint names[kQueryCount] = {};
        glGenQueries(static_cast<GLsizei>(kQueryCount), names);
        for (size_t index = 0; index < kQueryCount; ++index)
        {
            timing.queries[index].name = names[index];
        }
        timing.queriesCreated = true;

        GLint timestampBits = 0;
        glGetQueryiv(GL_TIMESTAMP, GL_QUERY_COUNTER_BITS, &timestampBits);
        timing.hasTimestamps = timestampBits > 0;
        CountDraws(timing);
    }

    CollectAnswers(timing);

    Clock::time_point now = Clock::now();
    Measurement& measurement = timing.measurement;
    if (measurement.running && !measurement.windowOver &&
        MillisecondsBetween(measurement.started, now) >= measurement.seconds * 1000.0)
    {
        measurement.windowOver = true;
        measurement.windowEnded = now;
        measurement.windowMilliseconds = MillisecondsBetween(measurement.started, now);
    }
    AnswerIfDone(timing, now);
    timing.measuringThisFrame = measurement.running && !measurement.windowOver;

    double interval = timing.hasPreviousDraw ? MillisecondsBetween(timing.previousDrawStart, now) : -1.0;
    if (interval >= 0.0 && interval < kLongestFrameMilliseconds)
    {
        timing.recentFrame.Add(interval);
    }
    if (timing.measuringThisFrame && measurement.previousFrameMeasured && interval >= 0.0)
    {
        measurement.frameMilliseconds.push_back(interval);
    }
    if (timing.measuringThisFrame)
    {
        measurement.previousFrameMeasured = true;
        ++measurement.frames;
    }
    timing.previousDrawStart = now;
    timing.hasPreviousDraw = true;

    timing.target = {x, y, width, height};
    if (timing.measuringThisFrame)
    {
        measurement.target = timing.target;
    }

    if (timing.measuringThisFrame && measurement.finish)
    {
        glFinish();
    }

    // Timed on the GPU: every frame of a measurement that asks for it, and
    // otherwise one in kSparseTimedFrames.
    bool isTimed = timing.measuringThisFrame ? measurement.timesGpu
                                             : (timing.drawsBegun % kSparseTimedFrames == 0);
    ++timing.drawsBegun;
    timing.activeQuery = -1;
    for (size_t index = 0; index < kQueryCount && isTimed; ++index)
    {
        if (!timing.queries[index].pending)
        {
            timing.activeQuery = static_cast<int>(index);
            break;
        }
    }
    if (timing.activeQuery >= 0)
    {
        Query& query = timing.queries[timing.activeQuery];
        query.markCount = 0;
        query.hasStamps = timing.hasTimestamps;
        if (query.hasStamps && !query.stampsCreated)
        {
            glGenQueries(static_cast<GLsizei>(query.stamps.size()), query.stamps.data());
            query.stampsCreated = true;
        }
        glBeginQuery(GL_TIME_ELAPSED, query.name);
    }

    timing.markCount = 0;
    timing.openCount = 0;
    timing.unmarkedOpen = 0;
    timing.frameStartDrawCalls = timing.drawCalls;
    timing.frameStartVertices = timing.vertices;
    timing.isDrawing = true;
    FrameTiming::BeginGameDraw();

    timing.drawStart = Clock::now();
}

void RenderTiming::EndGameDraw()
{
    Timing& timing = State();
    // A pass left open is ended with the frame: its debug group must not
    // outlive it.
    while (timing.isDrawing && (timing.openCount > 0 || timing.unmarkedOpen > 0))
    {
        EndPass();
    }
    timing.isDrawing = false;
    FrameTiming::EndGameDraw();
    timing.lastMarks = timing.marks;
    timing.lastMarkCount = timing.markCount;
    timing.lastDrawCalls = timing.drawCalls - timing.frameStartDrawCalls;
    timing.lastVertices = timing.vertices - timing.frameStartVertices;
    if (timing.measuringThisFrame)
    {
        timing.measurement.marks = timing.marks;
        timing.measurement.markCount = timing.markCount;
        timing.measurement.drawCalls = timing.lastDrawCalls;
        timing.measurement.vertices = timing.lastVertices;
    }

    if (timing.activeQuery >= 0)
    {
        glEndQuery(GL_TIME_ELAPSED);
        Query& query = timing.queries[timing.activeQuery];
        query.marks = timing.marks;
        query.markCount = timing.markCount;
        query.pending = true;
        query.measured = timing.measuringThisFrame;
        timing.activeQuery = -1;
    }

    if (timing.measuringThisFrame && timing.measurement.finish)
    {
        glFinish();
    }

    double cpuMilliseconds = MillisecondsBetween(timing.drawStart, Clock::now());
    timing.recentCpu.Add(cpuMilliseconds);
    if (timing.measuringThisFrame)
    {
        timing.measurement.cpuMilliseconds.push_back(cpuMilliseconds);
    }
    // Each pass's CPU, every frame (not only the ones the GPU times), and
    // what of the draw's CPU no outermost pass held.
    double inOutermost = 0.0;
    for (size_t index = 0; index < timing.markCount; ++index)
    {
        const PassMark& mark = timing.marks[index];
        PassStats& stats = StatsOf(timing, mark.name);
        stats.recentCpu.Add(mark.cpuMilliseconds);
        if (timing.measuringThisFrame)
        {
            stats.measuredCpu.push_back(mark.cpuMilliseconds);
        }
        if (mark.depth == 0)
        {
            inOutermost += mark.cpuMilliseconds;
        }
    }
    double outside = std::max(0.0, cpuMilliseconds - inOutermost);
    timing.recentCpuOutsidePasses.Add(outside);
    if (timing.measuringThisFrame)
    {
        timing.measurement.cpuOutsidePassesMilliseconds.push_back(outside);
    }
}

nlohmann::json RenderTiming::Describe()
{
    Timing& timing = State();
    nlohmann::json described;
    described["gpuMs"] = Summarize(timing.recentGpu.Values());
    described["cpuMs"] = Summarize(timing.recentCpu.Values());
    described["cpuOutsidePassesMs"] = Summarize(timing.recentCpuOutsidePasses.Values());
    described["frameMs"] = Summarize(timing.recentFrame.Values());
    described["target"] = DescribeRect(timing.target);
    described["measuring"] = timing.measurement.running;
    described["passes"] = DescribePasses(timing, timing.lastMarks, timing.lastMarkCount, false);
    described["drawCalls"] = timing.lastDrawCalls;
    described["vertices"] = timing.lastVertices;
    described["passTimes"] = timing.hasTimestamps;
    return described;
}

double RenderTiming::FramesPerSecond()
{
    std::vector<double> intervals = State().recentFrame.Values();
    double totalMilliseconds = 0.0;
    for (double interval : intervals)
    {
        totalMilliseconds += interval;
    }
    if (intervals.empty() || totalMilliseconds <= 0.0)
    {
        return 0.0;
    }

    return static_cast<double>(intervals.size()) * 1000.0 / totalMilliseconds;
}

bool RenderTiming::StartMeasurement(double seconds, bool finish, bool timesGpu, CommandReply reply,
                                    std::string& outReason)
{
    Timing& timing = State();
    if (timing.measurement.running)
    {
        outReason = "A measurement is already running.";
        return false;
    }

    timing.measurement = Measurement();
    for (PassStats& stats : timing.passes)
    {
        stats.measuredGpu.clear();
        stats.measuredCpu.clear();
    }
    timing.measurement.running = true;
    timing.measurement.finish = finish;
    timing.measurement.timesGpu = timesGpu;
    timing.measurement.seconds = seconds;
    timing.measurement.started = Clock::now();
    timing.measurement.reply = reply;
    return true;
}

void RenderTiming::CancelMeasurement(const std::string& why)
{
    Timing& timing = State();
    if (!timing.measurement.running)
    {
        return;
    }

    CommandReply reply = timing.measurement.reply;
    timing.measurement = Measurement();
    ForgetMeasuredQueries(timing);
    reply.Fail(why);
}

void RenderTiming::Release()
{
    CancelMeasurement("The application is closing.");

    Timing& timing = State();
    if (timing.queriesCreated)
    {
        for (Query& query : timing.queries)
        {
            glDeleteQueries(1, &query.name);
            if (query.stampsCreated)
            {
                glDeleteQueries(static_cast<GLsizei>(query.stamps.size()), query.stamps.data());
            }
        }
    }
    // The draw calls stay counted: the pointers are the process's, and the
    // driver's own are kept beside them.
    bool countsDraws = timing.countsDraws;
    timing = Timing();
    timing.countsDraws = countsDraws;
}
