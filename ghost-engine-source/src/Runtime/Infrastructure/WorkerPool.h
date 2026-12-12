#pragma once

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <functional>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

// A few threads that turn jobs into results off the main thread, for work
// that would hold a frame: a project's images decoded (TextureDecoder) and
// its mesh files read (MeshReader), which AssetService hands out and takes
// back a few a frame.
//
// The work function touches only the job it is handed; the queues cross
// under the mutex, moved, never shared. Finished results wait for the main
// thread at most `mostWaiting` at a time, so a pool that outruns its taker
// holds a bounded amount of what it made. The threads start with the first
// job and are joined, never detached, when the pool goes, after the job each
// is in.
//
// MAIN THREAD ONLY, but for the workers.
template <typename Job, typename Result>
class WorkerPool
{
public:
    using Work = std::function<Result(Job&)>;

    WorkerPool(Work work, std::size_t mostWaiting)
        : work(std::move(work)), mostWaiting(std::max<std::size_t>(mostWaiting, 1))
    {
    }

    WorkerPool(const WorkerPool&) = delete;
    WorkerPool& operator=(const WorkerPool&) = delete;

    ~WorkerPool()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            isStopping = true;
            queued.clear();
            finished.clear();
        }
        workAvailable.notify_all();
        finishedChanged.notify_all();
        for (std::thread& worker : workers)
        {
            worker.join();
        }
    }

    // Queues a job, starting the workers on the first.
    void Submit(Job job)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            queued.push_back(std::move(job));
            if (workers.empty())
            {
                std::size_t count = WorkerCount();
                for (std::size_t index = 0; index < count; ++index)
                {
                    workers.emplace_back(&WorkerPool::Run, this);
                }
            }
        }
        workAvailable.notify_one();
    }

    // A finished result, or false when none is ready yet.
    bool TakeFinished(Result& outResult)
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (finished.empty())
            {
                return false;
            }
            outResult = std::move(finished.front());
            finished.pop_front();
        }
        workAvailable.notify_one();
        return true;
    }

    // The next finished result, waiting for it; false when nothing is queued,
    // being worked on or waiting.
    bool WaitForFinished(Result& outResult)
    {
        {
            std::unique_lock<std::mutex> lock(mutex);
            finishedChanged.wait(lock, [this]()
            {
                return !finished.empty() || (queued.empty() && working == 0);
            });
            if (finished.empty())
            {
                return false;
            }
            outResult = std::move(finished.front());
            finished.pop_front();
        }
        workAvailable.notify_one();
        return true;
    }

    // Drops every queued job and every finished result. Jobs being worked on
    // finish and are dropped as they land.
    void Cancel()
    {
        {
            std::lock_guard<std::mutex> lock(mutex);
            queued.clear();
            finished.clear();
            ++cancelGeneration;
        }
        workAvailable.notify_all();
        finishedChanged.notify_all();
    }

private:
    // As many workers as leave the main thread and the GL driver's own a core
    // each, and no more than eight: past that the main thread's share, a few
    // results a frame, is what the work waits for.
    static std::size_t WorkerCount()
    {
        unsigned int cores = std::thread::hardware_concurrency();
        if (cores <= 2)
        {
            return 1;
        }
        return std::min<std::size_t>(cores - 2, 8);
    }

    void Run()
    {
        while (true)
        {
            Job job;
            unsigned long long takenGeneration = 0;
            {
                std::unique_lock<std::mutex> lock(mutex);
                workAvailable.wait(lock, [this]()
                {
                    return isStopping || (!queued.empty() && finished.size() < mostWaiting);
                });
                if (isStopping)
                {
                    return;
                }
                job = std::move(queued.front());
                queued.pop_front();
                ++working;
                takenGeneration = cancelGeneration;
            }

            Result result = work(job);
            job = Job();

            {
                std::lock_guard<std::mutex> lock(mutex);
                --working;
                // One taken before the last Cancel lands nowhere.
                if (!isStopping && takenGeneration == cancelGeneration)
                {
                    finished.push_back(std::move(result));
                }
            }
            finishedChanged.notify_all();
        }
    }

    Work work;
    std::size_t mostWaiting;

    mutable std::mutex mutex;
    std::condition_variable workAvailable;
    std::condition_variable finishedChanged;
    std::deque<Job> queued;
    std::deque<Result> finished;
    std::size_t working = 0;
    unsigned long long cancelGeneration = 0;
    bool isStopping = false;
    std::vector<std::thread> workers;
};
