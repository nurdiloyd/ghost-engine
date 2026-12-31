#include "GLBridge.h"
#include "Contexts/Contexts.h"
#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Services/LogService.h"
#include "Contexts/Services/TimeService.h"
#include "Contexts/Services/WindowService.h"
#include "Infrastructure/Bridges/NativeWindow.h"
#include "Infrastructure/BootTrace.h"
#include "Infrastructure/GLStateShadow.h"
#include "Infrastructure/GraphicsCards.h"
#include "Infrastructure/Input.h"
#include "Infrastructure/ReportSender.h"
#include "Infrastructure/SystemDialog.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

namespace
{
    // GLFW's own reasons, which it otherwise keeps to itself.
    void LogGlfwError(int errorCode, const char* description)
    {
        LogService::Error("[GLFW] " + std::to_string(errorCode) + ": " + (description != nullptr ? description : ""));
    }

    // The context asked for (graphics-quality.md D2): OpenGL 4.6 core on
    // Windows, 3.3 core anywhere else.
#ifdef _WIN32
    constexpr int kContextMajor = 4;
    constexpr int kContextMinor = 6;
    const char* const kContextName = "4.6";
    // The textures one stage of a program must be let read there.
    constexpr int kLeastSamplersAStage = 32;
#else
    constexpr int kContextMajor = 3;
    constexpr int kContextMinor = 3;
    const char* const kContextName = "3.3";
#endif

#ifdef _WIN32
    // The hidden cursor back in the middle of the window it is held in, as GLFW
    // puts it for the reports it takes itself: at an edge of a full screen it
    // would call up a taskbar that hides.
    void PutHeldCursorInMiddle(GLFWwindow* window)
    {
        HWND handle = glfwGetWin32Window(window);
        RECT client;
        if (GetForegroundWindow() != handle || !GetClientRect(handle, &client))
        {
            return;
        }
        POINT middle = {client.right / 2, client.bottom / 2};
        ClientToScreen(handle, &middle);
        SetCursorPos(middle.x, middle.y);
    }
#endif

    // GHOST_GL_DEBUG=1 in the environment: a debug context, its messages in
    // the log.
    bool WantsDriverMessages()
    {
        const char* asked = std::getenv("GHOST_GL_DEBUG");
        return asked != nullptr && asked[0] == '1';
    }

    // GHOST_PRETEND_OLD_GL=1 in the environment: an OpenGL no driver has is
    // asked for, so the start is refused as on a computer without the real
    // one, on a machine that has it.
    bool PretendsOldGl()
    {
        const char* asked = std::getenv("GHOST_PRETEND_OLD_GL");
        return asked != nullptr && asked[0] == '1';
    }

    // The driver's own messages (KHR_debug), each id once: an error or a
    // warning of undefined behaviour as an error, the rest as they are. The
    // groups RenderTiming pushes round each pass are not messages to read.
    void APIENTRY LogDriverMessage(GLenum source, GLenum type, GLuint id, GLenum severity, GLsizei length,
                                   const GLchar* message, const void* userParameter)
    {
        (void)source;
        (void)length;
        (void)userParameter;
        if (type == GL_DEBUG_TYPE_PUSH_GROUP || type == GL_DEBUG_TYPE_POP_GROUP ||
            severity == GL_DEBUG_SEVERITY_NOTIFICATION)
        {
            return;
        }

        static std::vector<GLuint> seenIds;
        if (std::find(seenIds.begin(), seenIds.end(), id) != seenIds.end())
        {
            return;
        }
        seenIds.push_back(id);

        const std::string line = "[GL] " + std::to_string(id) + ": " + (message != nullptr ? message : "");
        if (type == GL_DEBUG_TYPE_ERROR || type == GL_DEBUG_TYPE_UNDEFINED_BEHAVIOR)
        {
            LogService::Error(line);
        }
        else
        {
            LogService::Log(line);
        }
    }

    // Said where someone will see it as well as in the log: with no OpenGL of
    // the version asked for there is no window to draw an explanation in. The
    // graphics cards and their drivers are named with it: what a player sends
    // is a picture of the box, and the cause is nearly always one of them. It
    // is sent to the game's makers too, where it has any (ReportSender), under
    // the kind it is gathered by.
    void RefuseToStart(const std::string& kind, const std::string& reason)
    {
        const std::vector<GraphicsCards::Card> cards = GraphicsCards::Read();
        std::string text = reason;
        if (!cards.empty())
        {
            text += cards.size() == 1 ? "\n\nThis computer's graphics card:" : "\n\nThis computer's graphics cards:";
        }
        for (const GraphicsCards::Card& card : cards)
        {
            LogService::Error("[GLBridge] Graphics card: " + card.description + " [" + card.hardwareId + "]");
            text += "\n" + card.description;
        }
        ReportSender::TellOfRefusal(kind, text);
    }

    struct WindowRect
    {
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
    };

#ifdef _WIN32
    bool IsOnAnyMonitor(const WindowRect& area)
    {
        int count = 0;
        GLFWmonitor** monitors = glfwGetMonitors(&count);
        for (int index = 0; monitors != nullptr && index < count; index++)
        {
            const GLFWvidmode* mode = glfwGetVideoMode(monitors[index]);
            if (mode == nullptr)
            {
                continue;
            }
            int monitorX = 0;
            int monitorY = 0;
            glfwGetMonitorPos(monitors[index], &monitorX, &monitorY);
            if (area.x < monitorX + mode->width && area.x + area.width > monitorX &&
                area.y < monitorY + mode->height && area.y + area.height > monitorY)
            {
                return true;
            }
        }
        return false;
    }
#endif

    // Where a borderless window stands: over the whole of its display. On
    // Windows a window that covers its display exactly is taken off the
    // compositor, the GL driver putting its frames on the screen itself, so
    // whatever records the screen through the compositor (the Snipping Tool,
    // Windows.Graphics.Capture) keeps the one frame it saw first: a video of
    // a black or a still picture. One row more than the display, past an edge
    // no other display touches, keeps the window composed and the taskbar
    // still behind it. Measured on an RTX 5080 at 2560x1440: a capture got 1
    // frame in 1.5 s from the exact window, 90 from the one a row taller.
    WindowRect BorderlessRect(GLFWmonitor* monitor, const GLFWvidmode* videoMode)
    {
        WindowRect display;
        glfwGetMonitorPos(monitor, &display.x, &display.y);
        display.width = videoMode->width;
        display.height = videoMode->height;
#ifdef _WIN32
        struct Overhang
        {
            WindowRect beyondEdge;
            WindowRect window;
        };
        const Overhang overhangs[] = {
            {{display.x, display.y + display.height, display.width, 1},
             {display.x, display.y, display.width, display.height + 1}},
            {{display.x, display.y - 1, display.width, 1},
             {display.x, display.y - 1, display.width, display.height + 1}},
            {{display.x + display.width, display.y, 1, display.height},
             {display.x, display.y, display.width + 1, display.height}},
            {{display.x - 1, display.y, 1, display.height},
             {display.x - 1, display.y, display.width + 1, display.height}},
        };
        for (const Overhang& overhang : overhangs)
        {
            if (!IsOnAnyMonitor(overhang.beyondEdge))
            {
                return overhang.window;
            }
        }
        // Displays on every side: the row shows on the one below, as a line.
        return overhangs[0].window;
#else
        return display;
#endif
    }
}

namespace
{
    // Whether GLFW is up, so Wake from another thread never reaches it before
    // glfwInit or after glfwTerminate.
    std::atomic<bool> g_isGlfwUp{false};
}

GLBridge::GLBridge() 
    : m_window(nullptr) 
{
}

GLBridge::~GLBridge() 
{
    Shutdown();
}

bool GLBridge::Initialize(int width, int height, const char* title, bool isVisible) 
{
    LogService::Log("[GLBridge] Booting GLFW...");
    glfwSetErrorCallback(LogGlfwError);
    if (!glfwInit())
    {
        RefuseToStart("window-system", SystemDialog::Title() + " could not reach this computer's window system.");
        return false;
    }
    // OpenGL 4.6 core on Windows (graphics-quality.md D2): the frame is no
    // longer held to what a Mac's OpenGL has, so a program may read the 32
    // textures a stage a Windows driver gives, and compute, storage buffers
    // and timestamps are there to be used. Everywhere else 3.3 core, as
    // before, which a Mac answers with its 4.1. No deprecated call is made,
    // so forward-compatible costs nothing.
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, kContextMajor);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, PretendsOldGl() ? 9 : kContextMinor);
    glfwWindowHint(GLFW_OPENGL_PROFILE, GLFW_OPENGL_CORE_PROFILE);
    glfwWindowHint(GLFW_OPENGL_FORWARD_COMPAT, GL_TRUE);
    // GHOST_GL_DEBUG=1 asks for a debug context and has the driver's own
    // complaints written to the log (LogDriverMessage): for finding a wrong
    // call, never for a measurement, since a debug context costs time.
    const bool wantsDriverMessages = WantsDriverMessages();
    glfwWindowHint(GLFW_OPENGL_DEBUG_CONTEXT, wantsDriverMessages ? GLFW_TRUE : GLFW_FALSE);
#ifdef _WIN32
    // The window is sized in points, as on macOS: at 150 % a 1280x720 window
    // is 1920x1080 pixels. GetWindowSize and GetCursorPos below divide by the
    // content scale, so everything above the bridge counts in points
    // (windows-port.md D7).
    glfwWindowHint(GLFW_SCALE_TO_MONITOR, GLFW_TRUE);
#endif

    glfwWindowHint(GLFW_VISIBLE, isVisible ? GLFW_TRUE : GLFW_FALSE);

    LogService::Log("[GLBridge] Creating GLFW Window...");
    m_window = glfwCreateWindow(width, height, title, nullptr, nullptr);
    if (!m_window)
    {
        RefuseToStart("opengl-missing",
                      SystemDialog::Title() + " needs a graphics card and a driver with OpenGL " + kContextName +
                      ", and this computer offered none. Installing the newest driver from the card's maker (NVIDIA, "
                      "AMD or Intel) usually mends it; over Remote Desktop or in a virtual machine there may be none.");
        glfwTerminate();
        return false;
    }
    
    glfwMakeContextCurrent(m_window);

    LogService::Log("[GLBridge] Initializing GLAD...");
    if (!gladLoadGLLoader((GLADloadproc)glfwGetProcAddress))
    {
        RefuseToStart("opengl-functions",
                      SystemDialog::Title() + " could not load OpenGL from this computer's graphics driver. Installing "
                      "the newest driver from the card's maker (NVIDIA, AMD or Intel) usually mends it.");
        return false;
    }
    // Before anything else asks or sets the GL's state, so every answer it
    // keeps was set or asked through it (editor-performance.md M6).
    GLStateShadow::Install();

    // Before the version is judged, so a refusal's log says whose it was.
    LogService::Log(std::string("[GLBridge] GL_VERSION ") + reinterpret_cast<const char*>(glGetString(GL_VERSION)));
    LogService::Log(std::string("[GLBridge] GL_RENDERER ") + reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    LogService::Log(std::string("[GLBridge] GL_VENDOR ") + reinterpret_cast<const char*>(glGetString(GL_VENDOR)));

    // A machine without a GL driver hands out GDI's OpenGL 1.1, which glad
    // loads without complaint and whose first 3.3 call is a null pointer.
    // glad was generated for 3.3, so the version a newer context has is asked
    // of the context itself.
    GLint contextMajor = 0;
    GLint contextMinor = 0;
    if (GLAD_GL_VERSION_3_3 != 0)
    {
        glGetIntegerv(GL_MAJOR_VERSION, &contextMajor);
        glGetIntegerv(GL_MINOR_VERSION, &contextMinor);
    }
    const bool isNewEnough =
        contextMajor > kContextMajor || (contextMajor == kContextMajor && contextMinor >= kContextMinor);
    if (GLAD_GL_VERSION_3_3 == 0 || !isNewEnough)
    {
        RefuseToStart("opengl-old",
                      std::string("This computer's graphics driver offers OpenGL ") +
                      reinterpret_cast<const char*>(glGetString(GL_VERSION)) + "; " + SystemDialog::Title() +
                      " needs OpenGL " + kContextName + " or newer. Installing the newest driver from the graphics "
                      "card's maker (NVIDIA, AMD or Intel) usually mends it.");
        return false;
    }
    // What this driver says it can hold (sands-engine.md E58). The GL
    // specification has a driver refuse a program whose stage reads more
    // textures than it allows one where it finds that out, and some link it
    // all the same (NVIDIA's did, 33 against its 32); a texture larger than
    // it allows is not made. A log that says the limits is what tells such
    // a machine from a bug.
    struct Limit
    {
        GLenum name;
        const char* label;
    };
    const Limit limits[] = {{GL_MAX_TEXTURE_IMAGE_UNITS, "GL_MAX_TEXTURE_IMAGE_UNITS"},
                            {GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS, "GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS"},
                            {GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS, "GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS"},
                            {GL_MAX_TEXTURE_SIZE, "GL_MAX_TEXTURE_SIZE"},
                            {GL_MAX_ARRAY_TEXTURE_LAYERS, "GL_MAX_ARRAY_TEXTURE_LAYERS"}};
    for (const Limit& limit : limits)
    {
        GLint value = 0;
        glGetIntegerv(limit.name, &value);
        LogService::Log(std::string("[GLBridge] ") + limit.label + " " + std::to_string(value));
    }

#ifdef _WIN32
    // What the 4.6 context is asked for (graphics-quality.md D2). glad holds
    // each of these as an extension, set when the driver lists it, which a
    // driver does for what its core version took in as well. One that is
    // missing is said here, where the first feature built on it would
    // otherwise fail far from its cause.
    struct Extension
    {
        int isThere;
        const char* label;
    };
    const Extension extensions[] = {{GLAD_GL_ARB_compute_shader, "GL_ARB_compute_shader"},
                                    {GLAD_GL_ARB_shader_storage_buffer_object, "GL_ARB_shader_storage_buffer_object"},
                                    {GLAD_GL_ARB_shader_image_load_store, "GL_ARB_shader_image_load_store"},
                                    {GLAD_GL_ARB_clip_control, "GL_ARB_clip_control"},
                                    {GLAD_GL_ARB_multi_draw_indirect, "GL_ARB_multi_draw_indirect"},
                                    {GLAD_GL_ARB_texture_compression_bptc, "GL_ARB_texture_compression_bptc"},
                                    {GLAD_GL_KHR_debug, "GL_KHR_debug"}};
    for (const Extension& extension : extensions)
    {
        if (extension.isThere != 0)
        {
            LogService::Log(std::string("[GLBridge] ") + extension.label + " yes");
        }
        else
        {
            LogService::Error(std::string("[GLBridge] ") + extension.label +
                              " is not listed by this driver, though its OpenGL " + kContextName + " has it.");
        }
    }

    // A program is held to the textures a stage may read here
    // (GLProgram::SamplerLimit), and the engine's programs are written for
    // the 32 every Windows driver of a 4.6 GPU gives.
    GLint samplersAStage = 0;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS, &samplersAStage);
    if (samplersAStage < kLeastSamplersAStage)
    {
        RefuseToStart("opengl-textures",
                      "This computer's graphics driver lets one stage of a program read " +
                      std::to_string(samplersAStage) + " textures; " + SystemDialog::Title() + " needs " +
                      std::to_string(kLeastSamplersAStage) + ". Installing the newest driver from the graphics card's "
                      "maker may mend it.");
        return false;
    }
#endif

    if (wantsDriverMessages && GLAD_GL_KHR_debug != 0)
    {
        glEnable(GL_DEBUG_OUTPUT);
        glEnable(GL_DEBUG_OUTPUT_SYNCHRONOUS);
        glDebugMessageCallback(LogDriverMessage, nullptr);
        LogService::Log("[GLBridge] The driver's messages are written to the log (GHOST_GL_DEBUG).");
    }

    glfwSwapInterval(1);
    glfwSetWindowUserPointer(m_window, this);
    // The user's touch, which sets the editor's pace (WindowService): keys,
    // characters and the wheel are noted where they are handed on.
    glfwSetCursorPosCallback(m_window, CursorPositionCallback);
    glfwSetMouseButtonCallback(m_window, MouseButtonCallback);
    glfwSetCursorEnterCallback(m_window, CursorEnterCallback);
    glfwSetWindowFocusCallback(m_window, FocusCallback);
    glfwSetWindowIconifyCallback(m_window, IconifyCallback);
    glfwSetFramebufferSizeCallback(m_window, FramebufferSizeCallback);
    g_isGlfwUp.store(true);

    return true;
}

void GLBridge::UseRemoteWindow(IRemoteWindow* remoteWindow)
{
    m_remoteWindow = remoteWindow;
    if (m_remoteWindow != nullptr)
    {
        m_remoteWindow->BindFrame();
    }
    else
    {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
}

void GLBridge::SwapBuffers()
{
    if (m_window)
    {
        // The frame's work and its whole interval, which TimeService keeps
        // for the path tracer's budget (path-tracing.md M4): the wait for
        // the display is in the swap, so it is in the interval only.
        using Clock = std::chrono::steady_clock;
        Clock::time_point beforeSwap = Clock::now();
        // The frame's parts apart (editor-performance.md M0): the hand-over
        // to the window's shell, then the swap with its wait for the display.
        FrameTiming::BeforePresent();
        // A frame drawn for a window that is someone else's goes there first;
        // this window's own swap is still made, hidden as it is, for the wait
        // for the display that paces the loop.
        if (m_remoteWindow != nullptr)
        {
            m_remoteWindow->PresentFrame();
        }
        Clock::time_point afterPresent = Clock::now();
        FrameTiming::BeforeSwap();
        glfwSwapBuffers(m_window);
        if (m_remoteWindow != nullptr)
        {
            m_remoteWindow->BindFrame();
        }
        Clock::time_point afterSwap = Clock::now();
        if (m_hasSwapped)
        {
            std::chrono::duration<double, std::milli> work = beforeSwap - m_lastSwapEnd;
            std::chrono::duration<double, std::milli> interval = afterSwap - m_lastSwapEnd;
            Contexts::Get<TimeService>()->NoteSwap(work.count(), interval.count());
            std::chrono::duration<double, std::milli> present = afterPresent - beforeSwap;
            std::chrono::duration<double, std::milli> swap = afterSwap - afterPresent;
            FrameTiming::EndFrame(work.count(), present.count(), swap.count(), interval.count());
        }
        else
        {
            // The first frame has no interval: only the next one's start.
            FrameTiming::EndFrame(0.0, 0.0, 0.0, -1.0);
        }
#ifdef _WIN32
        if (!m_hasSwapped)
        {
            // How long the process took from its creation to its first frame
            // (editor-tabs.md M0: what a new tab costs).
            FILETIME creation;
            FILETIME exit;
            FILETIME kernel;
            FILETIME user;
            FILETIME now;
            if (GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
            {
                GetSystemTimePreciseAsFileTime(&now);
                ULARGE_INTEGER created;
                created.LowPart = creation.dwLowDateTime;
                created.HighPart = creation.dwHighDateTime;
                ULARGE_INTEGER current;
                current.LowPart = now.dwLowDateTime;
                current.HighPart = now.dwHighDateTime;
                // FILETIME counts 100 ns.
                double milliseconds = static_cast<double>(current.QuadPart - created.QuadPart) / 10000.0;
                char text[32];
                std::snprintf(text, sizeof(text), "%.0f", milliseconds);
                LogService::Log(std::string("[GLBridge] First frame swapped, ") + text +
                                " ms after the process was created.");
                BootTrace::Finish();
            }
        }
#endif
        m_lastSwapEnd = afterSwap;
        m_hasSwapped = true;
        if (m_isAwaitingShownFrame)
        {
            m_isAwaitingShownFrame = false;
            std::chrono::duration<double, std::milli> sinceRequest = afterSwap - m_showRequestedAt;
            char milliseconds[32];
            std::snprintf(milliseconds, sizeof(milliseconds), "%.1f", sinceRequest.count());
            LogService::Log(std::string("[Window] First frame shown, ") + milliseconds +
                            " ms after the request to show (swap " +
                            std::to_string(Contexts::Get<TimeService>()->NextSwap()) + ").");
        }
    }
}

void GLBridge::SetVisible(bool isVisible)
{
    if (!m_window)
    {
        return;
    }
    if (isVisible)
    {
        m_showRequestedAt = std::chrono::steady_clock::now();
        m_isAwaitingShownFrame = true;
        glfwShowWindow(m_window);
        LogService::Log("[Window] Shown.");
    }
    else
    {
        m_isAwaitingShownFrame = false;
        glfwHideWindow(m_window);
        LogService::Log("[Window] Hidden.");
    }
}

bool GLBridge::IsVisible() const
{
    return m_window != nullptr && glfwGetWindowAttrib(m_window, GLFW_VISIBLE) == GLFW_TRUE;
}

// GLFW's focus is its thread's active window, which a window of a process in
// the background can be without the system putting it in front; on Windows
// the system is asked which window has the foreground.
bool GLBridge::IsMinimized() const
{
    bool isMinimized = false;
    if (m_remoteWindow != nullptr && m_remoteWindow->IsWindowMinimized(&isMinimized))
    {
        return isMinimized;
    }
    return m_window != nullptr && glfwGetWindowAttrib(m_window, GLFW_ICONIFIED) == GLFW_TRUE;
}

void* GLBridge::SystemWindowHandle() const
{
#ifdef _WIN32
    return m_window != nullptr ? static_cast<void*>(glfwGetWin32Window(m_window)) : nullptr;
#else
    return nullptr;
#endif
}

bool GLBridge::IsForeground() const
{
    if (!m_window)
    {
        return false;
    }
#ifdef _WIN32
    return GetForegroundWindow() == glfwGetWin32Window(m_window);
#else
    return IsWindowFocused();
#endif
}

// On Windows the frame is the window's whole rectangle, its invisible resize
// edges included, as the system places it (GetWindowRect, SetWindowPos), in
// the desktop's pixels divided by the content scale: GLFW's own position and
// size are its client area's, from which it works the frame out by the
// system's caption, and the editor's window draws its own caption in the
// client area (BendGUI's UseOwnTitleBar), so a frame set through GLFW comes
// back a caption higher and taller. Elsewhere GLFW's, in points.
void GLBridge::SetFrame(int x, int y, int width, int height)
{
    if (!m_window)
    {
        return;
    }
#ifdef _WIN32
    double scale = GetContentScale();
    SetWindowPos(glfwGetWin32Window(m_window), nullptr, static_cast<int>(std::lround(x * scale)),
                 static_cast<int>(std::lround(y * scale)), static_cast<int>(std::lround(width * scale)),
                 static_cast<int>(std::lround(height * scale)), SWP_NOZORDER | SWP_NOACTIVATE);
#else
    glfwSetWindowPos(m_window, x, y);
    glfwSetWindowSize(m_window, width, height);
#endif
}

void GLBridge::GetFrame(int* x, int* y, int* width, int* height) const
{
    if (!m_window)
    {
        return;
    }
#ifdef _WIN32
    RECT rectangle = {};
    GetWindowRect(glfwGetWin32Window(m_window), &rectangle);
    double scale = GetContentScale();
    *x = static_cast<int>(std::lround(rectangle.left / scale));
    *y = static_cast<int>(std::lround(rectangle.top / scale));
    *width = static_cast<int>(std::lround((rectangle.right - rectangle.left) / scale));
    *height = static_cast<int>(std::lround((rectangle.bottom - rectangle.top) / scale));
#else
    glfwGetWindowPos(m_window, x, y);
    glfwGetWindowSize(m_window, width, height);
#endif
}

void GLBridge::PollEvents()
{
    if (m_isRawMotionHeld && NativeWindow::TakeRawMouseMotion(&m_rawTravelX, &m_rawTravelY))
    {
        WindowService::NoteUserInput(WindowService::Touch::Pointer);
#ifdef _WIN32
        PutHeldCursorInMiddle(m_window);
#endif
    }
    glfwPollEvents();
    if (m_remoteWindow == nullptr)
    {
        return;
    }
    TakeRemoteEvents();
    m_remoteWindow->FollowWindow();
}

void GLBridge::TakeRemoteEvents()
{
    IRemoteWindow::Event event;
    while (m_remoteWindow->TakeEvent(event))
    {
        WindowService::NoteUserInput(WindowService::Touch::LinkEvent);
        if (event.type == IRemoteWindow::Event::Type::Key && m_keyCallback)
        {
            m_keyCallback(event.key, event.scancode, event.action, event.modifiers);
        }
        else if (event.type == IRemoteWindow::Event::Type::Character && m_charCallback)
        {
            m_charCallback(event.codepoint);
        }
        else if (event.type == IRemoteWindow::Event::Type::Scroll && m_scrollCallback)
        {
            m_scrollCallback(event.x, event.y);
        }
    }
}

void GLBridge::WaitEvents(double seconds)
{
    glfwWaitEventsTimeout(seconds);
    if (m_remoteWindow != nullptr)
    {
        // A tab is woken by the shell when it hands it a key (TabLink): taken
        // now, or a tab asleep with a field focused (its caret's beat) or idle
        // left the user's typing in the link until something else made it
        // draw without sleeping, an agent's request or the pointer.
        TakeRemoteEvents();
        m_remoteWindow->FollowWindow();
    }
}

void GLBridge::Wake()
{
    if (g_isGlfwUp.load())
    {
        glfwPostEmptyEvent();
    }
}

void GLBridge::GetFramebufferSize(int* width, int* height) const
{
    if (m_remoteWindow != nullptr && m_remoteWindow->GetFramebufferSize(width, height))
    {
        return;
    }
    if (m_window)
    {
        glfwGetFramebufferSize(m_window, width, height);
    }
}

void* GLBridge::GetNativeWindow() const 
{
    return m_window;
}

bool GLBridge::ShouldClose() const 
{
    return m_window ? glfwWindowShouldClose(m_window) : true;
}

void* GLBridge::CreateBackgroundContext()
{
    if (m_window == nullptr)
    {
        return nullptr;
    }
    // The hints the window was made with still stand (the version, the
    // profile, a debug context), so the driver compiles for this context
    // what it compiles for the window's, and its cache serves both. GLFW
    // puts back the context that was current here once it has made it.
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    return glfwCreateWindow(1, 1, "Ghost Engine background context", nullptr, nullptr);
}

void GLBridge::MakeBackgroundContextCurrent(void* context)
{
    glfwMakeContextCurrent(static_cast<GLFWwindow*>(context));
}

void GLBridge::DestroyBackgroundContext(void* context)
{
    if (context != nullptr)
    {
        glfwDestroyWindow(static_cast<GLFWwindow*>(context));
    }
}

void GLBridge::Shutdown() 
{
    if (m_window) 
    {
        LogService::Log("[GLBridge] Shutting down window system...");
        g_isGlfwUp.store(false);
        glfwDestroyWindow(m_window);
        glfwTerminate();
        m_window = nullptr;
    }
}

void GLBridge::SetRefreshCallback(std::function<void()> callback) 
{
    m_refreshCallback = callback;
    if (m_window)
    {
        glfwSetWindowRefreshCallback(m_window, WindowRefreshCallback);
    }
}

void GLBridge::WindowRefreshCallback(GLFWwindow* window) 
{
    GLBridge* bridge = static_cast<GLBridge*>(glfwGetWindowUserPointer(window));
    if (bridge && bridge->m_refreshCallback) 
    {
        bridge->m_refreshCallback();
    }
}

void GLBridge::Viewport(int x, int y, int width, int height) const
{
    glViewport(x, y, width, height);
}

void GLBridge::EnableScissor(int x, int y, int width, int height) const
{
    glEnable(GL_SCISSOR_TEST);
    glScissor(x, y, width, height);
}

void GLBridge::DisableScissor() const
{
    glDisable(GL_SCISSOR_TEST);
}

void GLBridge::ReadPixels(int width, int height, void* pixels) const
{
    if (m_remoteWindow != nullptr)
    {
        m_remoteWindow->BindFrame();
    }
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGB, GL_UNSIGNED_BYTE, pixels);
}

// In window points. On macOS GLFW already counts so. Elsewhere it counts in
// pixels, so the framebuffer is divided by the content scale: the engine has
// no UI scale, only a ratio of pixels to points, and this keeps that ratio
// the display's (windows-port.md D7).
void GLBridge::GetWindowSize(int* width, int* height) const
{
    if (m_remoteWindow != nullptr && m_remoteWindow->GetWindowSize(width, height))
    {
        return;
    }
    if (!m_window)
    {
        return;
    }
#ifdef __APPLE__
    glfwGetWindowSize(m_window, width, height);
#else
    int framebufferWidth = 0;
    int framebufferHeight = 0;
    glfwGetFramebufferSize(m_window, &framebufferWidth, &framebufferHeight);
    float scale = GetContentScale();
    *width = static_cast<int>(std::lround(framebufferWidth / scale));
    *height = static_cast<int>(std::lround(framebufferHeight / scale));
#endif
}

void GLBridge::GetCursorPos(double* xpos, double* ypos) const
{
    if (m_remoteWindow != nullptr && m_remoteWindow->GetCursorPos(xpos, ypos))
    {
        return;
    }
    if (!m_window)
    {
        return;
    }
    glfwGetCursorPos(m_window, xpos, ypos);
    *xpos += m_rawTravelX;
    *ypos += m_rawTravelY;
#ifndef __APPLE__
    double scale = GetContentScale();
    *xpos /= scale;
    *ypos /= scale;
#endif
}

float GLBridge::GetContentScale() const
{
    float remoteScale = 1.0f;
    if (m_remoteWindow != nullptr && m_remoteWindow->GetContentScale(&remoteScale))
    {
        return remoteScale;
    }
    if (!m_window)
    {
        return 1.0f;
    }
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    glfwGetWindowContentScale(m_window, &scaleX, &scaleY);
    return scaleX > 0.0f ? scaleX : 1.0f;
}

bool GLBridge::IsLeftMouseButtonDown() const
{
    bool isDown = false;
    if (m_remoteWindow != nullptr && m_remoteWindow->IsMouseButtonDown(0, &isDown))
    {
        return isDown;
    }
    return m_window ? (glfwGetMouseButton(m_window, GLFW_MOUSE_BUTTON_LEFT) == GLFW_PRESS) : false;
}

bool GLBridge::IsMiddleMouseButtonDown() const
{
    bool isDown = false;
    if (m_remoteWindow != nullptr && m_remoteWindow->IsMouseButtonDown(1, &isDown))
    {
        return isDown;
    }
    return m_window ? (glfwGetMouseButton(m_window, GLFW_MOUSE_BUTTON_MIDDLE) == GLFW_PRESS) : false;
}

bool GLBridge::IsRightMouseButtonDown() const
{
    bool isDown = false;
    if (m_remoteWindow != nullptr && m_remoteWindow->IsMouseButtonDown(2, &isDown))
    {
        return isDown;
    }
    return m_window ? (glfwGetMouseButton(m_window, GLFW_MOUSE_BUTTON_RIGHT) == GLFW_PRESS) : false;
}

void GLBridge::SetCursorCaptured(bool captured)
{
    if (m_remoteWindow != nullptr && m_remoteWindow->SetCursorCaptured(captured))
    {
        return;
    }
    if (!m_window)
    {
        return;
    }
    // GLFW's disabled cursor is hidden and held, and its position goes on
    // counting the mouse's travel: what mouse look reads. Raw motion skips the
    // system's acceleration; macOS does not offer it and keeps its own curve.
    glfwSetInputMode(m_window, GLFW_CURSOR, captured ? GLFW_CURSOR_DISABLED : GLFW_CURSOR_NORMAL);
    m_isRawMotionHeld = false;
    m_rawTravelX = 0.0;
    m_rawTravelY = 0.0;
    if (glfwRawMouseMotionSupported())
    {
        glfwSetInputMode(m_window, GLFW_RAW_MOUSE_MOTION, captured ? GLFW_TRUE : GLFW_FALSE);
        m_isRawMotionHeld = captured;
    }
}

bool GLBridge::IsWindowFocused() const
{
    bool isFocused = false;
    if (m_remoteWindow != nullptr && m_remoteWindow->IsWindowFocused(&isFocused))
    {
        return isFocused;
    }
    if (m_window == nullptr || glfwGetWindowAttrib(m_window, GLFW_FOCUSED) != GLFW_TRUE)
    {
        return false;
    }
#ifdef _WIN32
    // GLFW asks for its own thread's active window, which a window opened
    // while the user is at another program is too, though Windows left that
    // one in front: the keys go there, and this one is behind it.
    return GetForegroundWindow() == glfwGetWin32Window(m_window);
#else
    return true;
#endif
}

namespace
{
    constexpr unsigned int kSony = 0x054c;
    constexpr unsigned int kNintendo = 0x057e;

    // The maker of the pad Steam stands in for with one of its own, which
    // every game sees as Xbox's: Steam names it in a file whose path it hands
    // the games it starts ("VID=0x054c"). 0 for none. Read again every few
    // seconds, since a pad may be changed for another.
    unsigned int MakerBehindSteam()
    {
        static unsigned int s_maker = 0;
        static bool s_isRead = false;
        static std::chrono::steady_clock::time_point s_readAt;
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        if (s_isRead && now - s_readAt < std::chrono::seconds(3))
        {
            return s_maker;
        }
        s_isRead = true;
        s_readAt = now;
        s_maker = 0;
        const char* path = std::getenv("SteamVirtualGamepadInfo");
        if (path == nullptr || path[0] == '\0')
        {
            return s_maker;
        }
        std::ifstream file(std::filesystem::u8path(path));
        std::string line;
        while (s_maker == 0 && std::getline(file, line))
        {
            if (line.rfind("VID=", 0) == 0)
            {
                s_maker = static_cast<unsigned int>(std::strtoul(line.c_str() + 4, nullptr, 0));
            }
        }
        return s_maker;
    }

    GamepadKind KindOfGamepad(int joystick)
    {
        // "030000004c050000c405000000000000": the maker's number is the third
        // and fourth pair, its low byte first; one read through XInput says
        // "xinput" in their place.
        const char* guid = glfwGetJoystickGUID(joystick);
        const std::string name = (guid != nullptr) ? guid : "";
        unsigned int maker = 0;
        if (name.rfind("78696e707574", 0) == 0)
        {
            maker = MakerBehindSteam();
        }
        else if (name.size() >= 12)
        {
            const std::string low = name.substr(8, 2);
            const std::string high = name.substr(10, 2);
            maker = static_cast<unsigned int>(std::strtoul((high + low).c_str(), nullptr, 16));
        }
        return (maker == kSony)       ? GamepadKind::PlayStation
               : (maker == kNintendo) ? GamepadKind::Nintendo
                                      : GamepadKind::Xbox;
    }
}

bool GLBridge::ReadGamepad(GamepadState& outState) const
{
    outState = GamepadState();
    if (m_window == nullptr)
    {
        return false;
    }
    // The first joystick GLFW has a standard mapping for. One that is not
    // there costs nothing to ask about: GLFW polls only those it has seen
    // connected. A tab reads the pad itself, as every process may, and its
    // host says whether the window is in front.
    for (int joystick = GLFW_JOYSTICK_1; joystick <= GLFW_JOYSTICK_LAST; ++joystick)
    {
        GLFWgamepadstate state;
        if (glfwJoystickIsGamepad(joystick) != GLFW_TRUE || glfwGetGamepadState(joystick, &state) != GLFW_TRUE)
        {
            continue;
        }
        outState.isConnected = true;
        outState.kind = KindOfGamepad(joystick);
        // GLFW's buttons and axes are in the facade's order (Input.h).
        for (int button = 0; button < static_cast<int>(GamepadButton::Count) && button <= GLFW_GAMEPAD_BUTTON_LAST;
             ++button)
        {
            outState.buttons[button] = state.buttons[button] == GLFW_PRESS;
        }
        outState.axes[static_cast<int>(GamepadAxis::LeftX)] = state.axes[GLFW_GAMEPAD_AXIS_LEFT_X];
        outState.axes[static_cast<int>(GamepadAxis::LeftY)] = state.axes[GLFW_GAMEPAD_AXIS_LEFT_Y];
        outState.axes[static_cast<int>(GamepadAxis::RightX)] = state.axes[GLFW_GAMEPAD_AXIS_RIGHT_X];
        outState.axes[static_cast<int>(GamepadAxis::RightY)] = state.axes[GLFW_GAMEPAD_AXIS_RIGHT_Y];
        // A trigger let go is -1 to GLFW.
        outState.axes[static_cast<int>(GamepadAxis::LeftTrigger)] =
            std::clamp(0.5f * (state.axes[GLFW_GAMEPAD_AXIS_LEFT_TRIGGER] + 1.0f), 0.0f, 1.0f);
        outState.axes[static_cast<int>(GamepadAxis::RightTrigger)] =
            std::clamp(0.5f * (state.axes[GLFW_GAMEPAD_AXIS_RIGHT_TRIGGER] + 1.0f), 0.0f, 1.0f);
        return true;
    }
    return false;
}

void GLBridge::SetClipboardString(const char* str) const
{
    if (m_window) glfwSetClipboardString(m_window, str);
}

std::string GLBridge::GetClipboardString() const
{
    const char* text = (m_window != nullptr) ? glfwGetClipboardString(m_window) : nullptr;
    return (text != nullptr) ? std::string(text) : std::string();
}

double GLBridge::GetTime() const
{
    return glfwGetTime();
}

void GLBridge::SetCharCallback(std::function<void(unsigned int)> callback)
{
    m_charCallback = callback;
    if (m_window) glfwSetCharCallback(m_window, CharCallback);
}

void GLBridge::SetKeyCallback(std::function<void(int, int, int, int)> callback)
{
    m_keyCallback = callback;
    if (m_window) glfwSetKeyCallback(m_window, KeyCallback);
}

void GLBridge::SetScrollCallback(std::function<void(double, double)> callback)
{
    m_scrollCallback = callback;
    if (m_window) glfwSetScrollCallback(m_window, ScrollCallback);
}

void GLBridge::CharCallback(GLFWwindow* window, unsigned int codepoint)
{
    WindowService::NoteUserInput(WindowService::Touch::Character);
    GLBridge* bridge = static_cast<GLBridge*>(glfwGetWindowUserPointer(window));
    if (bridge && bridge->m_charCallback) bridge->m_charCallback(codepoint);
}

void GLBridge::KeyCallback(GLFWwindow* window, int key, int scancode, int action, int mods)
{
    WindowService::NoteUserInput(WindowService::Touch::Key);
    GLBridge* bridge = static_cast<GLBridge*>(glfwGetWindowUserPointer(window));
    if (bridge && bridge->m_keyCallback) bridge->m_keyCallback(key, scancode, action, mods);
}

void GLBridge::ScrollCallback(GLFWwindow* window, double xoffset, double yoffset)
{
    WindowService::NoteUserInput(WindowService::Touch::Wheel);
    GLBridge* bridge = static_cast<GLBridge*>(glfwGetWindowUserPointer(window));
    if (bridge && bridge->m_scrollCallback) bridge->m_scrollCallback(xoffset, yoffset);
}

void GLBridge::CursorPositionCallback(GLFWwindow* window, double x, double y)
{
    // Only a pointer that moved: the system also tells a window of a pointer
    // that stands still over it, when what is around it changes.
    GLBridge* bridge = static_cast<GLBridge*>(glfwGetWindowUserPointer(window));
    if (bridge != nullptr && x == bridge->m_lastPointerX && y == bridge->m_lastPointerY)
    {
        return;
    }
    if (bridge != nullptr)
    {
        bridge->m_lastPointerX = x;
        bridge->m_lastPointerY = y;
    }
    WindowService::NoteUserInput(WindowService::Touch::Pointer);
}

void GLBridge::MouseButtonCallback(GLFWwindow* window, int button, int action, int mods)
{
    WindowService::NoteUserInput(WindowService::Touch::Button);
}

void GLBridge::CursorEnterCallback(GLFWwindow* window, int entered)
{
    WindowService::NoteUserInput(WindowService::Touch::PointerEnter);
}

void GLBridge::FocusCallback(GLFWwindow* window, int focused)
{
    WindowService::NoteUserInput(WindowService::Touch::Focus);
}

void GLBridge::IconifyCallback(GLFWwindow* window, int iconified)
{
    WindowService::NoteUserInput(WindowService::Touch::Minimise);
}

void GLBridge::FramebufferSizeCallback(GLFWwindow* window, int width, int height)
{
    WindowService::NoteUserInput(WindowService::Touch::Size);
}

void GLBridge::Show()
{
    if (m_window)
    {
        glfwShowWindow(m_window);
        glfwFocusWindow(m_window);
    }
}

void GLBridge::SetTitle(const std::string& title)
{
    if (m_window)
    {
        glfwSetWindowTitle(m_window, title.c_str());
    }
}

GLFWmonitor* GLBridge::MonitorOfWindow() const
{
    int count = 0;
    GLFWmonitor** monitors = glfwGetMonitors(&count);
    GLFWmonitor* best = glfwGetPrimaryMonitor();
    if (!m_window || monitors == nullptr)
    {
        return best;
    }
    int windowX = 0;
    int windowY = 0;
    int windowWidth = 0;
    int windowHeight = 0;
    glfwGetWindowPos(m_window, &windowX, &windowY);
    glfwGetWindowSize(m_window, &windowWidth, &windowHeight);
    long long bestOverlap = 0;
    for (int index = 0; index < count; index++)
    {
        const GLFWvidmode* mode = glfwGetVideoMode(monitors[index]);
        if (mode == nullptr)
        {
            continue;
        }
        int monitorX = 0;
        int monitorY = 0;
        glfwGetMonitorPos(monitors[index], &monitorX, &monitorY);
        long long overlapWidth = std::max(0, std::min(windowX + windowWidth, monitorX + mode->width) -
                                                 std::max(windowX, monitorX));
        long long overlapHeight = std::max(0, std::min(windowY + windowHeight, monitorY + mode->height) -
                                                  std::max(windowY, monitorY));
        if (overlapWidth * overlapHeight > bestOverlap)
        {
            bestOverlap = overlapWidth * overlapHeight;
            best = monitors[index];
        }
    }
    return best;
}

void GLBridge::SetDisplayMode(DisplayMode mode, int windowWidth, int windowHeight)
{
    if (!m_window)
    {
        return;
    }
    m_hasPendingMode = false;
    if (mode == DisplayMode::Fullscreen && NativeWindow::HasSystemFullscreen())
    {
        // From an ordinary framed window: the system's full screen takes one
        // that may be resized, and puts it back as it was when it ends.
        NativeWindow::HideMenuBarAndDock(false);
        if (!NativeWindow::IsInSystemFullscreen(m_window))
        {
            glfwSetWindowAttrib(m_window, GLFW_DECORATED, GLFW_TRUE);
            glfwSetWindowAttrib(m_window, GLFW_RESIZABLE, GLFW_TRUE);
            NativeWindow::SetSystemFullscreen(m_window, true);
        }
        m_displayMode = DisplayMode::Fullscreen;
        return;
    }
    if (NativeWindow::IsInSystemFullscreen(m_window))
    {
        // Out first; the rest once the animation is over, since a frame set
        // while it runs is the one it is taking the window back from.
        NativeWindow::SetSystemFullscreen(m_window, false);
        m_hasPendingMode = true;
        m_pendingMode = mode;
        m_pendingWidth = windowWidth;
        m_pendingHeight = windowHeight;
        return;
    }
    ApplyDisplayMode(mode, windowWidth, windowHeight);
}

void GLBridge::UpdateDisplayMode()
{
    if (!m_window || NativeWindow::IsInSystemFullscreen(m_window))
    {
        return;
    }
    if (m_hasPendingMode)
    {
        m_hasPendingMode = false;
        ApplyDisplayMode(m_pendingMode, m_pendingWidth, m_pendingHeight);
        return;
    }
    bool isBorderless = m_displayMode == DisplayMode::Borderless ||
                        (m_displayMode == DisplayMode::Fullscreen && !NativeWindow::HasSystemFullscreen());
    if (!isBorderless)
    {
        return;
    }
    // Kept so: some frames after the system's full screen says it is over,
    // AppKit puts back the menu bar and the frame the window had before it,
    // over what was asked since.
    NativeWindow::HideMenuBarAndDock(true);
    GLFWmonitor* monitor = MonitorOfWindow();
    const GLFWvidmode* videoMode = (monitor != nullptr) ? glfwGetVideoMode(monitor) : nullptr;
    if (videoMode == nullptr)
    {
        return;
    }
    WindowRect wanted = BorderlessRect(monitor, videoMode);
    int windowX = 0;
    int windowY = 0;
    int windowWidth = 0;
    int windowHeight = 0;
    glfwGetWindowPos(m_window, &windowX, &windowY);
    glfwGetWindowSize(m_window, &windowWidth, &windowHeight);
    if (windowX != wanted.x || windowY != wanted.y || windowWidth != wanted.width || windowHeight != wanted.height)
    {
        ApplyDisplayMode(m_displayMode, 0, 0);
    }
}

void GLBridge::ApplyDisplayMode(DisplayMode mode, int windowWidth, int windowHeight)
{
    GLFWmonitor* monitor = MonitorOfWindow();
    const GLFWvidmode* videoMode = (monitor != nullptr) ? glfwGetVideoMode(monitor) : nullptr;

    if (mode == DisplayMode::Windowed || videoMode == nullptr)
    {
        NativeWindow::HideMenuBarAndDock(false);
        glfwSetWindowAttrib(m_window, GLFW_DECORATED, GLFW_TRUE);
        glfwSetWindowAttrib(m_window, GLFW_RESIZABLE, GLFW_TRUE);
        // Points everywhere above the bridge; GLFW counts a window in pixels
        // where it is not macOS (GetWindowSize).
        double scale = 1.0;
#ifndef __APPLE__
        scale = GetContentScale();
#endif
        int width = static_cast<int>(std::lround(windowWidth * scale));
        int height = static_cast<int>(std::lround(windowHeight * scale));
        glfwSetWindowSize(m_window, width, height);
        if (monitor != nullptr)
        {
            int areaX = 0;
            int areaY = 0;
            int areaWidth = 0;
            int areaHeight = 0;
            glfwGetMonitorWorkarea(monitor, &areaX, &areaY, &areaWidth, &areaHeight);
            glfwSetWindowPos(m_window, areaX + std::max(0, (areaWidth - width) / 2),
                             areaY + std::max(0, (areaHeight - height) / 2));
        }
        m_displayMode = DisplayMode::Windowed;
        return;
    }

    // Borderless, and full screen where the system has none of its own: an
    // ordinary window with no frame over the whole display, at the display's
    // own resolution (D17), and on Windows a row past it (BorderlessRect).
    // Not GLFW's full screen, which raises the window above every other
    // app's and, kept up when the game is not in front, would stay above
    // them.
    WindowRect cover = BorderlessRect(monitor, videoMode);
    glfwSetWindowAttrib(m_window, GLFW_DECORATED, GLFW_FALSE);
    glfwSetWindowAttrib(m_window, GLFW_RESIZABLE, GLFW_FALSE);
    glfwSetWindowPos(m_window, cover.x, cover.y);
    glfwSetWindowSize(m_window, cover.width, cover.height);
    NativeWindow::HideMenuBarAndDock(true);
    m_displayMode = mode;
}

DisplayMode GLBridge::CurrentDisplayMode() const
{
    return m_hasPendingMode ? m_pendingMode : m_displayMode;
}

void GLBridge::SetVsync(bool isOn)
{
    if (m_window)
    {
        glfwSwapInterval(isOn ? 1 : 0);
    }
}

DisplayInfo GLBridge::GetDisplayInfo() const
{
    DisplayInfo info;
    GLFWmonitor* monitor = MonitorOfWindow();
    const GLFWvidmode* videoMode = (monitor != nullptr) ? glfwGetVideoMode(monitor) : nullptr;
    if (videoMode == nullptr)
    {
        return info;
    }
    float scaleX = 1.0f;
    float scaleY = 1.0f;
    glfwGetMonitorContentScale(monitor, &scaleX, &scaleY);
    const char* name = glfwGetMonitorName(monitor);
    info.refreshRate = videoMode->refreshRate;
    info.name = (name != nullptr) ? name : "";
#ifdef __APPLE__
    // A mode's size is in points on macOS, in pixels elsewhere.
    info.pointWidth = videoMode->width;
    info.pointHeight = videoMode->height;
    info.pixelWidth = static_cast<int>(std::lround(videoMode->width * scaleX));
    info.pixelHeight = static_cast<int>(std::lround(videoMode->height * scaleY));
#else
    info.pixelWidth = videoMode->width;
    info.pixelHeight = videoMode->height;
    info.pointWidth = static_cast<int>(std::lround(videoMode->width / scaleX));
    info.pointHeight = static_cast<int>(std::lround(videoMode->height / scaleY));
#endif
    return info;
}

void GLBridge::RequestClose()
{
    if (m_window)
    {
        glfwSetWindowShouldClose(m_window, GLFW_TRUE);
    }
}
