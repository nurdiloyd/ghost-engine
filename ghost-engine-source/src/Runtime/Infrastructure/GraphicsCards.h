#pragma once

#include <string>
#include <vector>

// The graphics cards in this computer as the system lists them, asked with no
// OpenGL: what a start that found none, or too old a one, says of the machine
// (GLBridge), where glGetString has nothing to answer. On Windows every display
// adapter that is there, one with no screen on it and one whose driver does not
// work included; elsewhere none.
namespace GraphicsCards
{
    struct Card
    {
        // For someone to read: "NVIDIA GeForce RTX 5080, driver 32.0.16.2147
        // of 2026-11-28", and after it what is wrong where Windows knows it:
        // that the driver is Windows' own and not the maker's, or the number
        // of the problem its Device Manager shows.
        std::string description;
        // The system's name of the hardware, "PCI\VEN_10DE&DEV_2C02&...",
        // which tells the card where its driver does not.
        std::string hardwareId;
    };

    // Asks the system each time.
    std::vector<Card> Read();
    // Their descriptions on one line, for a report; empty for none.
    std::string InWords(const std::vector<Card>& cards);
}
