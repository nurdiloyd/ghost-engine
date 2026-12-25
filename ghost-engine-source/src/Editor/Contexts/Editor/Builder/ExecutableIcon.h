#pragma once

#ifdef _WIN32

#include <filesystem>
#include <string>

// A game's own icon in its exported Windows executable, in place of the
// engine's the player was linked with (GhostEngine.rc.in). The icon is a .ico
// the project's manifest names ("icon"), carried over as it stands: every size
// it holds is drawn by whoever made it, a tiny one as its own picture if they
// wish, and none is scaled here.
//
// The one name it is written under is GLFW_ICON, the name GLFW's window class
// loads, so the window, the title bar and the taskbar wear it as Explorer
// does.
//
// Threading: any thread; the export's worker calls it. It logs nothing.
class ExecutableIcon
{
public:
    // Puts the icons of `iconFile` into `executable`, every icon it had taken
    // out. False with the reason in `problem` when the file is no icon or the
    // executable cannot be written; the executable is then as it was.
    static bool Replace(const std::filesystem::path& executable, const std::filesystem::path& iconFile,
                        std::string& problem);
};

#endif
