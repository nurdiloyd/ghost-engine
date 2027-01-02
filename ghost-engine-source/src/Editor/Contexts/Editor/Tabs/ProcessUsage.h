#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <map>
#include <string>
#include <vector>

// WHAT A WINDOW'S PROCESSES TAKE OF THE MACHINE: the processor and the memory
// of each, and of all of them together, as the window's bottom-right corner
// (EditorUI::DrawUsage) and its tab strip say them. The shell measures, once a
// second, its own process and every tab's from outside, so a tab that does not
// answer is measured too, and writes what it found in its record (shell.json),
// where the tabs read it (TabService). An editor with no tabs measures itself.
//
// The processor's share is of the whole machine, every core of it, and the
// memory is what is the process's alone and held in RAM: the two numbers Task
// Manager gives a process, and the memory the one Activity Monitor does. What
// a process started, a build's compilers among it, is a program of its own
// and not counted.
//
// Main thread only.
class ProcessUsage
{
public:
    struct Usage
    {
        // False until it has been measured twice, since a processor's share is
        // what was taken between two readings.
        bool isKnown = false;
        double cpuPercent = 0.0;
        unsigned long long memoryBytes = 0;
    };

    // Reads each of these processes again; one that is not named is forgotten,
    // and one that has ended is unknown.
    void Measure(const std::vector<long>& processIds);

    Usage Of(long processId) const;
    // Of all of them together: known once one of them is.
    Usage Total() const;

    // What was measured, as the shell's record carries it, and read back from
    // there; anything else there is read as nothing measured.
    nlohmann::json ToJson() const;
    void FromJson(const nlohmann::json& json);

    // "CPU 12% · RAM 1.8 GB", and as a tab has room for it "12% · 1.8 GB":
    // under ten percent with a decimal, and megabytes whole.
    static std::string Describe(const Usage& usage);
    static std::string DescribeShortly(const Usage& usage);

private:
    struct Reading
    {
        double cpuMilliseconds = 0.0;
        std::chrono::steady_clock::time_point readAt;
    };

    std::map<long, Reading> readings;
    std::map<long, Usage> usages;
};
