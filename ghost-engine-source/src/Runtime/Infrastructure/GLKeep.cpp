#include "Infrastructure/GLKeep.h"

#include <chrono>
#include <map>

namespace
{
    // How long a set waits to be taken back. A build's new renderer takes
    // its set in the frame the old one gave it up; a project closed for
    // Home leaves its set unasked.
    constexpr double kKeepSeconds = 5.0;

    struct KeptSet
    {
        GLKeep::Objects objects;
        std::chrono::steady_clock::time_point keptAt;
    };

    struct Kept
    {
        std::map<std::string, KeptSet> sets;
        bool isClosed = false;
    };

    Kept& TheKept()
    {
        static Kept kept;
        return kept;
    }

    void Delete(const GLKeep::Objects& objects)
    {
        if (objects.framebuffer != 0)
        {
            glDeleteFramebuffers(1, &objects.framebuffer);
        }
        if (objects.texture != 0)
        {
            glDeleteTextures(1, &objects.texture);
        }
        if (objects.sampler != 0)
        {
            glDeleteSamplers(1, &objects.sampler);
        }
    }
}

void GLKeep::Keep(const std::string& key, const Objects& objects)
{
    Kept& kept = TheKept();
    if (kept.isClosed)
    {
        Delete(objects);
        return;
    }
    auto found = kept.sets.find(key);
    if (found != kept.sets.end())
    {
        Delete(found->second.objects);
    }
    kept.sets[key] = KeptSet{objects, std::chrono::steady_clock::now()};
}

bool GLKeep::Take(const std::string& key, Objects& outObjects)
{
    Kept& kept = TheKept();
    auto found = kept.sets.find(key);
    if (found == kept.sets.end())
    {
        return false;
    }
    outObjects = found->second.objects;
    kept.sets.erase(found);
    return true;
}

void GLKeep::LetGoOfStale()
{
    Kept& kept = TheKept();
    if (kept.sets.empty())
    {
        return;
    }
    const auto now = std::chrono::steady_clock::now();
    for (auto set = kept.sets.begin(); set != kept.sets.end();)
    {
        if (std::chrono::duration<double>(now - set->second.keptAt).count() > kKeepSeconds)
        {
            Delete(set->second.objects);
            set = kept.sets.erase(set);
        }
        else
        {
            ++set;
        }
    }
}

void GLKeep::LetGoOfAll()
{
    Kept& kept = TheKept();
    for (const auto& [key, set] : kept.sets)
    {
        Delete(set.objects);
    }
    kept.sets.clear();
    kept.isClosed = true;
}
