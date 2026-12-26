#pragma once

#ifdef _WIN32

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// What an exported Windows executable says of itself: its icon and its version
// block. The player it is a copy of was linked with the engine's
// (GhostEngine.rc.in), and a game wears its own in their place.
//
// Threading: any thread; the export's worker calls it. It logs nothing.
class ExecutableResources
{
public:
    // The game as Windows is to name it. Its title is what the taskbar's menu,
    // the Task Manager and Explorer show for the program.
    struct Details
    {
        std::string title;
        // The project's own number, 0 for one without.
        int version = 0;
        // <title>.exe, as the export named it.
        std::string fileName;
        // Whose game it is, empty for a project that does not say.
        std::string company;
    };

    // Puts the icons of `icon`, the bytes of a .ico, into `executable`, every icon it
    // had taken out. Every size the file holds is carried over as it stands:
    // it was drawn by whoever made it, a tiny one as its own picture if they
    // wished, and none is scaled here. The one name they are written under is
    // GLFW_ICON, the name GLFW's window class loads, so the window, the title
    // bar and the taskbar wear it as Explorer does.
    //
    // False with the reason in `problem` when it is no icon or the
    // executable cannot be written; the executable is then as it was.
    static bool SetIcon(const std::filesystem::path& executable, const std::vector<uint8_t>& icon,
                        std::string& problem);

    // Writes the version block anew from `details`. No company is named for a
    // game that names none: the engine's maker need not be the game's. False
    // as SetIcon is.
    static bool SetDetails(const std::filesystem::path& executable, const Details& details, std::string& problem);
};

#endif
