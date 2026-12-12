#include "Contexts/Game/FrameCapture.h"
#include "Contexts/Contexts.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/TimeService.h"
#include "Plugins/stb_image_write.h"

#include <array>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace
{
    // One frame on its way to disk: RGB rows bottom-up, as GL reads them. No
    // alpha: the target's is what blending left in it, below one at an edge
    // the window shows opaque.
    struct WrittenFrame
    {
        std::string path;
        int width = 0;
        int height = 0;
        std::vector<unsigned char> pixels;
    };

    // The writer thread and what it is handed. Joinable: Finish closes and
    // joins it.
    struct Writer
    {
        std::thread thread;
        std::mutex mutex;
        std::condition_variable changed;
        std::deque<WrittenFrame> queue;
        bool isClosing = false;
        unsigned int written = 0;
        std::string failure;
    };

    // The capture running, on the main thread: how many frames it wants, how
    // many it has read into the two pack buffers (a frame is copied out of its
    // buffer a frame after it was read), and how many it has handed on.
    struct Capture
    {
        bool isRunning = false;
        std::string directory;
        unsigned int count = 0;
        unsigned int framesRead = 0;
        unsigned int framesHanded = 0;
        // The first frame read while the game ran, or -1.
        int firstRunningFrame = -1;
        // The application's frame (TimeService's count) the last one was read
        // in, or the capture started in: the game steps every frame, so one
        // gone by unread is a step the capture does not show.
        unsigned int lastAppFrame = 0;
        int width = 0;
        int height = 0;
        std::array<GLuint, 2> packBuffers = {0, 0};
        std::array<bool, 2> isPending = {false, false};
        std::array<unsigned int, 2> frameOf = {0, 0};
        CommandReply reply;
        std::unique_ptr<Writer> writer;
    };
    Capture capture;

    // The frames waiting for the writer at most: a Debug build's PNG takes the
    // better part of a second, and a frame at 2528x1422 is 14 MB, so the main
    // thread waits rather than queue the whole capture in memory. Waiting
    // changes nothing in the frames: the game is stepped by the fixed step.
    constexpr size_t kLargestQueue = 6;
    constexpr float kFixedStepSeconds = 1.0f / 60.0f;

    void WriterLoop(Writer* writer)
    {
        while (true)
        {
            WrittenFrame frame;
            {
                std::unique_lock<std::mutex> lock(writer->mutex);
                writer->changed.wait(lock, [writer]()
                {
                    return writer->isClosing || !writer->queue.empty();
                });
                if (writer->queue.empty())
                {
                    return;
                }
                frame = std::move(writer->queue.front());
                writer->queue.pop_front();
            }
            // Bottom-up rows, as every PNG the engine writes is flipped
            // (AgentServer's screenshot sets the same).
            stbi_flip_vertically_on_write(1);
            bool wrote = stbi_write_png(frame.path.c_str(), frame.width, frame.height, 3, frame.pixels.data(),
                                        frame.width * 3) != 0;
            std::lock_guard<std::mutex> lock(writer->mutex);
            if (!wrote && writer->failure.empty())
            {
                writer->failure = "could not write " + frame.path;
            }
            ++writer->written;
            writer->changed.notify_all();
        }
    }

    void ReleaseBuffers()
    {
        for (GLuint& buffer : capture.packBuffers)
        {
            if (buffer != 0)
            {
                glDeleteBuffers(1, &buffer);
                buffer = 0;
            }
        }
        capture.isPending = {false, false};
    }

    // Closes the writer: what it has been handed written, or with
    // `dropsQueued` only what it has begun; joined; and how many frames are
    // on disk.
    unsigned int StopWriter(bool dropsQueued)
    {
        if (capture.writer == nullptr)
        {
            return 0;
        }
        {
            std::lock_guard<std::mutex> lock(capture.writer->mutex);
            if (dropsQueued)
            {
                capture.writer->queue.clear();
            }
            capture.writer->isClosing = true;
        }
        capture.writer->changed.notify_all();
        if (capture.writer->thread.joinable())
        {
            capture.writer->thread.join();
        }
        unsigned int written = capture.writer->written;
        capture.writer.reset();
        return written;
    }

    // Ends the capture: the writer closed (drained, or for a capture that
    // failed, what it had not begun dropped), the fixed step let go, and the
    // request answered.
    void Finish(bool succeeded, const std::string& message, const nlohmann::json& data)
    {
        StopWriter(!succeeded);
        ReleaseBuffers();
        Contexts::Get<TimeService>()->HoldFixedStep(0.0f, 0);
        capture.isRunning = false;
        CommandReply reply = capture.reply;
        if (succeeded)
        {
            reply.Succeed(message, data);
        }
        else
        {
            reply.Fail(message, data);
        }
    }

    std::string FramePath(unsigned int frame)
    {
        char name[32];
        std::snprintf(name, sizeof(name), "frame-%04u.png", frame);
        return (std::filesystem::path(capture.directory) / name).string();
    }

    // A read frame's pixels, out of its pack buffer and onto the writer's
    // queue, once there is room on it.
    void Hand(int slot)
    {
        size_t size = static_cast<size_t>(capture.width) * static_cast<size_t>(capture.height) * 3;
        WrittenFrame frame;
        frame.path = FramePath(capture.frameOf[slot]);
        frame.width = capture.width;
        frame.height = capture.height;
        frame.pixels.resize(size);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, capture.packBuffers[slot]);
        void* mapped = glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, static_cast<GLsizeiptr>(size), GL_MAP_READ_BIT);
        if (mapped != nullptr)
        {
            std::memcpy(frame.pixels.data(), mapped, size);
            glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        capture.isPending[slot] = false;

        Writer* writer = capture.writer.get();
        std::unique_lock<std::mutex> lock(writer->mutex);
        writer->changed.wait(lock, [writer]()
        {
            return writer->queue.size() < kLargestQueue;
        });
        writer->queue.push_back(std::move(frame));
        writer->changed.notify_all();
        ++capture.framesHanded;
    }

    // Answers a capture whose frames are all handed to the writer, once the
    // writer has written them; `waits` blocks until it has.
    void AnswerOnceWritten(bool waits)
    {
        Writer* writer = capture.writer.get();
        unsigned int count = capture.count;
        std::string failure;
        {
            std::unique_lock<std::mutex> lock(writer->mutex);
            if (waits)
            {
                writer->changed.wait(lock, [writer, count]()
                {
                    return writer->written >= count;
                });
            }
            if (writer->written < count)
            {
                return;
            }
            failure = writer->failure;
        }
        nlohmann::json data = {{"frames", capture.count},
                               {"directory", capture.directory},
                               {"first", FramePath(0)},
                               {"last", FramePath(capture.count - 1)},
                               {"width", capture.width},
                               {"height", capture.height},
                               {"stepSeconds", kFixedStepSeconds},
                               {"firstRunningFrame", capture.firstRunningFrame}};
        if (!failure.empty())
        {
            Finish(false, "The capture stopped: " + failure + ".", data);
            return;
        }
        Finish(true, "Captured " + std::to_string(capture.count) + " frames.", data);
    }
}

bool FrameCapture::Start(unsigned int count, const std::string& directory, CommandReply reply, std::string& outWhy)
{
    if (capture.isRunning)
    {
        outWhy = "A capture is already running.";
        return false;
    }
    std::error_code error;
    std::filesystem::create_directories(directory, error);
    std::error_code statusError;
    if (!std::filesystem::is_directory(directory, statusError))
    {
        const std::error_code& cause = error ? error : statusError;
        outWhy = "The directory " + directory + " cannot be made" + (cause ? " (" + cause.message() + ")" : "") + ".";
        return false;
    }

    capture = Capture();
    capture.isRunning = true;
    capture.directory = directory;
    capture.count = count;
    capture.reply = reply;
    capture.writer = std::make_unique<Writer>();
    capture.writer->thread = std::thread(WriterLoop, capture.writer.get());
    // Started at a frame's beginning, so its first frame is read this frame
    // or, from the frame's end, the next.
    capture.lastAppFrame = Contexts::Get<TimeService>()->GetFrameCount() - 1;
    // This frame's step and every captured frame's: the frame drawn next shows
    // the world this frame's step leaves.
    Contexts::Get<TimeService>()->HoldFixedStep(kFixedStepSeconds, count + 1);
    return true;
}

void FrameCapture::AfterPresent(GLuint resolvedFramebuffer, int width, int height, bool isRunning)
{
    if (!capture.isRunning)
    {
        return;
    }
    unsigned int appFrame = Contexts::Get<TimeService>()->GetFrameCount();
    bool readsThisFrame = capture.framesRead < capture.count;
    if (readsThisFrame && capture.framesRead == 0)
    {
        capture.width = width;
        capture.height = height;
        size_t size = static_cast<size_t>(width) * static_cast<size_t>(height) * 3;
        for (GLuint& buffer : capture.packBuffers)
        {
            glGenBuffers(1, &buffer);
            glBindBuffer(GL_PIXEL_PACK_BUFFER, buffer);
            glBufferData(GL_PIXEL_PACK_BUFFER, static_cast<GLsizeiptr>(size), nullptr, GL_STREAM_READ);
        }
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
    }
    else if (readsThisFrame && (width != capture.width || height != capture.height))
    {
        Abort("the game's picture changed size");
        return;
    }
    if (readsThisFrame && capture.framesRead == 0 && appFrame > capture.lastAppFrame + 2)
    {
        // Not drawn since it started (another screen of the editor in front
        // of the game): the step it holds is running out unseen.
        Abort("the game was not drawn after the capture started");
        return;
    }
    if (readsThisFrame && capture.framesRead > 0 && appFrame != capture.lastAppFrame + 1)
    {
        // Stepped and not drawn (another screen of the editor in front of
        // it): the frames would not be consecutive.
        Abort("a frame went by without the game drawn");
        return;
    }

    // Last frame's pixels, which the GPU has by now, go to the writer; this
    // frame's are read into the buffer they leave.
    int slot = static_cast<int>(capture.framesRead % 2);
    int previousSlot = 1 - slot;
    if (capture.isPending[previousSlot])
    {
        Hand(previousSlot);
    }
    if (readsThisFrame)
    {
        GLint readFramebuffer = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, resolvedFramebuffer);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, capture.packBuffers[slot]);
        glPixelStorei(GL_PACK_ALIGNMENT, 1);
        glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, nullptr);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        capture.isPending[slot] = true;
        capture.frameOf[slot] = capture.framesRead;
        if (isRunning && capture.firstRunningFrame < 0)
        {
            capture.firstRunningFrame = static_cast<int>(capture.framesRead);
        }
        capture.lastAppFrame = appFrame;
        ++capture.framesRead;
    }

    if (capture.framesHanded >= capture.count)
    {
        AnswerOnceWritten(false);
    }
}

void FrameCapture::Abort(const std::string& why)
{
    if (!capture.isRunning)
    {
        return;
    }
    if (capture.framesRead >= capture.count)
    {
        // Every frame is read: what is left is writing them, which needs
        // nothing the cause takes away, so the capture is answered as done.
        for (int slot = 0; slot < 2; ++slot)
        {
            if (capture.isPending[slot])
            {
                Hand(slot);
            }
        }
        AnswerOnceWritten(true);
        return;
    }
    // What is on disk once the writer stops: the frames it had begun, not
    // the ones still queued for it.
    unsigned int written = StopWriter(true);
    LogService::Log("[FrameCapture] Stopped after " + std::to_string(written) + " frames: " + why + ".");
    Finish(false, "The capture stopped after " + std::to_string(written) + " frames, because " + why + ".",
           {{"frames", written}, {"directory", capture.directory}});
}

bool FrameCapture::IsRunning()
{
    return capture.isRunning;
}

void FrameCapture::Shutdown()
{
    Abort("the application is closing");
}
