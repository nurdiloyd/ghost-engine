// The spike behind .claude/plans/editor-tabs-shell.md (S1): four ways of
// showing one of several processes' OpenGL pictures in one place on the
// screen, each switched back and forth and measured with the same stick, a
// thread that reads a patch of the screen as fast as it can and counts every
// sample that is not one of the pictures' own colours (a flash).
//
//   shell   One window, the controller's. Each tab process draws with OpenGL
//           into Direct3D 11 textures it shares (WGL_NV_DX_interop2), and the
//           shell, an OpenGL program too, opens them and draws the front
//           tab's. Chrome's shape, option (a) of the plan.
//   peer    A window a process, one shown: the target draws a frame hidden,
//           shows itself, and the other hides. What editor-tabs.md M3 built.
//   reveal  As peer, but the target shows itself cloaked (DWMWA_CLOAK), swaps
//           --frames frames, and only then lifts the cloak. Option (c).
//   cloak   Every window always shown and all but one cloaked: a switch
//           lifts one cloak and lowers the other. Option (c), the other way.
//   child   Each process's window a WS_CHILD of the controller's window,
//           across processes, the front one raised. Option (b).
//
// Windows only. Nothing of the engine's is used: Win32, WGL, Direct3D 11.
//
// Build (after vcvars64.bat):
//   cl /nologo /O2 /EHsc /std:c++17 editor-tabs-shell-spike.cpp /link user32.lib gdi32.lib opengl32.lib d3d11.lib dxgi.lib dwmapi.lib
// Run:
//   editor-tabs-shell-spike.exe measure <shell|peer|reveal|cloak|child>
//       [--switches 40] [--interval 350] [--tabs 2] [--frames 2]
//       [--deadline 0] [--rect 1260,20,1280,751] [--work 0] [--framed]
//       [--own-caption] [--activate] [--hide-early] [--late-frame 0]
//       [--pace-dwm] [--marks 0] [--hang] [--kill] [--resize]
// --work is milliseconds of work before each frame a tab draws, --framed
// gives the windows the system's frame, --own-caption brings the client area
// up over the caption as the editor's own title bar does, and --activate
// shows a window as the editor's handover does, in front and with the focus
// (it takes the user's). --hide-early (peer) has the old window hide as soon
// as the new one is shown, before the new one's next frame is swapped, and
// --late-frame (peer, reveal) has a window wait that long, once shown, before
// that frame. --pace-dwm (shell) paces a tab by DwmFlush rather than by the
// swap of its hidden window. --marks has the front tab change colour that
// many times and times each from the frame drawn to the sampler seeing it.
// It prints one line of JSON. The windows are topmost and never take the
// focus; nothing must cover the middle of the rectangle while it runs.

#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define UNICODE
#define _UNICODE
#include <windows.h>

#include <GL/gl.h>
#include <d3d11.h>
#include <dwmapi.h>
#include <dxgi.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

namespace
{
    constexpr int kTextureCount = 3;
    constexpr int kMaxWorkers = 4;
    constexpr int kStripHeight = 34;
    constexpr int kPatchSize = 16;

    constexpr GLenum kFramebuffer = 0x8D40;
    constexpr GLenum kReadFramebuffer = 0x8CA8;
    constexpr GLenum kDrawFramebuffer = 0x8CA9;
    constexpr GLenum kColorAttachment0 = 0x8CE0;
    constexpr GLenum kFramebufferComplete = 0x8CD5;
    constexpr GLenum kAccessReadOnly = 0x0000;
    constexpr GLenum kAccessReadWrite = 0x0001;

    enum class Mode
    {
        Shell,
        Peer,
        Reveal,
        Cloak,
        Child
    };

    enum Command : LONG
    {
        CommandNone = 0,
        CommandShow,
        CommandHide,
        CommandReveal,
        CommandUncloak,
        CommandCloak,
        CommandRaise,
        CommandHang,
        CommandResize,
        CommandMark,
        CommandQuit
    };

    // What a worker and the controller share: a named file mapping each.
    struct SharedBlock
    {
        // The controller's.
        volatile LONG command;
        volatile LONG commandSerial;
        volatile LONG commandArgument;
        volatile LONG wantedWidth;
        volatile LONG wantedHeight;
        // The worker's. `sequence` is odd while the fields after it change.
        volatile LONG acknowledgedSerial;
        volatile LONG sequence;
        volatile LONG generation;
        volatile LONG width;
        volatile LONG height;
        volatile LONG latest;
        volatile LONGLONG frameCounter;
        volatile LONGLONG publishTicks;
        volatile LONGLONG textureHandles[kTextureCount];
        volatile LONGLONG windowHandle;
        // When the first frame in the colour a CommandMark asked for was
        // drawn, before it was swapped or published.
        volatile LONGLONG markTicks;
        volatile LONG isReady;
        volatile LONG hasFailed;
        char renderer[128];
        char adapter[128];
        char failure[256];
    };

    struct Color
    {
        int red;
        int green;
        int blue;
    };

    const Color kTabColors[kMaxWorkers] = {{38, 70, 120}, {36, 110, 70}, {120, 50, 44}, {96, 80, 30}};
    const Color kBarColor = {230, 200, 80};
    const Color kStripColor = {60, 60, 64};

    using GenFramebuffersFunction = void(APIENTRY*)(GLsizei, GLuint*);
    using DeleteFramebuffersFunction = void(APIENTRY*)(GLsizei, const GLuint*);
    using BindFramebufferFunction = void(APIENTRY*)(GLenum, GLuint);
    using FramebufferTexture2DFunction = void(APIENTRY*)(GLenum, GLenum, GLenum, GLuint, GLint);
    using CheckFramebufferStatusFunction = GLenum(APIENTRY*)(GLenum);
    using BlitFramebufferFunction = void(APIENTRY*)(GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLint, GLbitfield,
                                                    GLenum);
    using SwapIntervalFunction = BOOL(WINAPI*)(int);
    using GetExtensionsStringFunction = const char*(WINAPI*)(HDC);
    using CreateContextAttribsFunction = HGLRC(WINAPI*)(HDC, HGLRC, const int*);
    using DxOpenDeviceFunction = HANDLE(WINAPI*)(void*);
    using DxCloseDeviceFunction = BOOL(WINAPI*)(HANDLE);
    using DxRegisterObjectFunction = HANDLE(WINAPI*)(HANDLE, void*, GLuint, GLenum, GLenum);
    using DxUnregisterObjectFunction = BOOL(WINAPI*)(HANDLE, HANDLE);
    using DxLockObjectsFunction = BOOL(WINAPI*)(HANDLE, GLint, HANDLE*);

    GenFramebuffersFunction glGenFramebuffers = nullptr;
    DeleteFramebuffersFunction glDeleteFramebuffers = nullptr;
    BindFramebufferFunction glBindFramebuffer = nullptr;
    FramebufferTexture2DFunction glFramebufferTexture2D = nullptr;
    CheckFramebufferStatusFunction glCheckFramebufferStatus = nullptr;
    BlitFramebufferFunction glBlitFramebuffer = nullptr;
    SwapIntervalFunction wglSwapIntervalEXT = nullptr;
    GetExtensionsStringFunction wglGetExtensionsStringARB = nullptr;
    DxOpenDeviceFunction wglDXOpenDeviceNV = nullptr;
    DxCloseDeviceFunction wglDXCloseDeviceNV = nullptr;
    DxRegisterObjectFunction wglDXRegisterObjectNV = nullptr;
    DxUnregisterObjectFunction wglDXUnregisterObjectNV = nullptr;
    DxLockObjectsFunction wglDXLockObjectsNV = nullptr;
    DxLockObjectsFunction wglDXUnlockObjectsNV = nullptr;

    LONGLONG g_ticksPerSecond = 1;

    LONGLONG Ticks()
    {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        return now.QuadPart;
    }

    double Milliseconds(LONGLONG ticks)
    {
        return static_cast<double>(ticks) * 1000.0 / static_cast<double>(g_ticksPerSecond);
    }

    // Set once a process: the window draws its own title bar, as the editor's
    // does (BendGUI's UseOwnTitleBar): the client area is brought up over the
    // caption, and the system paints no caption when the focus changes.
    bool g_ownsCaption = false;

    LRESULT CALLBACK WindowProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (g_ownsCaption && message == WM_NCCALCSIZE && wParam == TRUE)
        {
            NCCALCSIZE_PARAMS* sizes = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
            LONG windowTop = sizes->rgrc[0].top;
            LRESULT result = DefWindowProcW(window, message, wParam, lParam);
            if (result != 0)
            {
                return result;
            }
            sizes->rgrc[0].top = windowTop;
            return 0;
        }
        if (g_ownsCaption && message == WM_NCACTIVATE)
        {
            return DefWindowProcW(window, message, wParam, -1);
        }
        // As GLFW's window class: no background brush and nothing erased, so
        // what a window shows before its first frame is the system's doing.
        if (message == WM_ERASEBKGND)
        {
            return 1;
        }
        if (message == WM_MOUSEACTIVATE && (GetWindowLongW(window, GWL_EXSTYLE) & WS_EX_NOACTIVATE) != 0)
        {
            return MA_NOACTIVATE;
        }
        if (message == WM_CLOSE)
        {
            PostQuitMessage(0);
            return 0;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    void RegisterWindowClass()
    {
        WNDCLASSEXW windowClass = {};
        windowClass.cbSize = sizeof(windowClass);
        windowClass.style = CS_OWNDC | CS_HREDRAW | CS_VREDRAW;
        windowClass.lpfnWndProc = WindowProcedure;
        windowClass.hInstance = GetModuleHandleW(nullptr);
        windowClass.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        windowClass.lpszClassName = L"GhostShellSpike";
        RegisterClassExW(&windowClass);
    }

    void PumpMessages()
    {
        MSG message;
        while (PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE))
        {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
    }

    struct GlWindow
    {
        HWND window = nullptr;
        HDC deviceContext = nullptr;
        HGLRC context = nullptr;
        bool hasInterop = false;
    };

    template <typename FunctionType>
    void LoadFunction(FunctionType& function, const char* name)
    {
        function = reinterpret_cast<FunctionType>(wglGetProcAddress(name));
    }

    // An OpenGL 3.3 core, forward-compatible context, as the engine's.
    bool MakeGlContext(HWND window, GlWindow& outWindow, std::string& outFailure)
    {
        outWindow.window = window;
        outWindow.deviceContext = GetDC(window);
        PIXELFORMATDESCRIPTOR descriptor = {};
        descriptor.nSize = sizeof(descriptor);
        descriptor.nVersion = 1;
        descriptor.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
        descriptor.iPixelType = PFD_TYPE_RGBA;
        descriptor.cColorBits = 32;
        descriptor.cDepthBits = 24;
        descriptor.cStencilBits = 8;
        int format = ChoosePixelFormat(outWindow.deviceContext, &descriptor);
        if (format == 0 || !SetPixelFormat(outWindow.deviceContext, format, &descriptor))
        {
            outFailure = "no pixel format";
            return false;
        }
        HGLRC legacyContext = wglCreateContext(outWindow.deviceContext);
        if (legacyContext == nullptr || !wglMakeCurrent(outWindow.deviceContext, legacyContext))
        {
            outFailure = "no legacy context";
            return false;
        }
        CreateContextAttribsFunction createContextAttribs = nullptr;
        LoadFunction(createContextAttribs, "wglCreateContextAttribsARB");
        if (createContextAttribs == nullptr)
        {
            outFailure = "no wglCreateContextAttribsARB";
            return false;
        }
        // Major 3, minor 3, core profile, forward compatible.
        const int attributes[] = {0x2091, 3, 0x2092, 3, 0x9126, 0x0001, 0x2094, 0x0002, 0};
        outWindow.context = createContextAttribs(outWindow.deviceContext, nullptr, attributes);
        if (outWindow.context == nullptr)
        {
            outFailure = "no 3.3 core context";
            return false;
        }
        wglMakeCurrent(outWindow.deviceContext, outWindow.context);
        wglDeleteContext(legacyContext);

        LoadFunction(glGenFramebuffers, "glGenFramebuffers");
        LoadFunction(glDeleteFramebuffers, "glDeleteFramebuffers");
        LoadFunction(glBindFramebuffer, "glBindFramebuffer");
        LoadFunction(glFramebufferTexture2D, "glFramebufferTexture2D");
        LoadFunction(glCheckFramebufferStatus, "glCheckFramebufferStatus");
        LoadFunction(glBlitFramebuffer, "glBlitFramebuffer");
        LoadFunction(wglSwapIntervalEXT, "wglSwapIntervalEXT");
        LoadFunction(wglGetExtensionsStringARB, "wglGetExtensionsStringARB");
        LoadFunction(wglDXOpenDeviceNV, "wglDXOpenDeviceNV");
        LoadFunction(wglDXCloseDeviceNV, "wglDXCloseDeviceNV");
        LoadFunction(wglDXRegisterObjectNV, "wglDXRegisterObjectNV");
        LoadFunction(wglDXUnregisterObjectNV, "wglDXUnregisterObjectNV");
        LoadFunction(wglDXLockObjectsNV, "wglDXLockObjectsNV");
        LoadFunction(wglDXUnlockObjectsNV, "wglDXUnlockObjectsNV");
        if (glGenFramebuffers == nullptr || glBlitFramebuffer == nullptr || wglSwapIntervalEXT == nullptr)
        {
            outFailure = "no framebuffer objects";
            return false;
        }
        const char* extensions =
            (wglGetExtensionsStringARB != nullptr) ? wglGetExtensionsStringARB(outWindow.deviceContext) : "";
        outWindow.hasInterop = extensions != nullptr && std::strstr(extensions, "WGL_NV_DX_interop2") != nullptr &&
                               wglDXOpenDeviceNV != nullptr && wglDXRegisterObjectNV != nullptr &&
                               wglDXLockObjectsNV != nullptr;
        wglSwapIntervalEXT(1);
        return true;
    }

    void ClearRectangle(int x, int y, int width, int height, const Color& color)
    {
        glEnable(GL_SCISSOR_TEST);
        glScissor(x, y, width, height);
        glClearColor(color.red / 255.0f, color.green / 255.0f, color.blue / 255.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        glDisable(GL_SCISSOR_TEST);
    }

    // A tab's picture: its own colour, and a bar along the bottom that moves
    // every frame, so a frame shown twice or left out can be seen.
    void DrawPicture(int width, int height, int colorIndex, LONGLONG frame)
    {
        glViewport(0, 0, width, height);
        ClearRectangle(0, 0, width, height, kTabColors[colorIndex % kMaxWorkers]);
        int travel = std::max(1, width - 60);
        ClearRectangle(static_cast<int>((frame * 6) % travel), 20, 60, 30, kBarColor);
    }

    // Set once a process: a window with the system's frame and caption, as the
    // editor's is under its own title bar, rather than a bare rectangle.
    bool g_isFramed = false;
    // Set once a process: windows that may be activated, as an application's
    // are, rather than ones that never take the focus.
    bool g_activates = false;

    HWND MakeTopLevelWindow(int x, int y, int width, int height, bool isVisible, bool clipsChildren)
    {
        DWORD style = (g_isFramed ? WS_OVERLAPPEDWINDOW : WS_POPUP) | (clipsChildren ? WS_CLIPCHILDREN : 0);
        DWORD extendedStyle = WS_EX_TOPMOST | (g_activates ? 0 : (WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW));
        HWND window = CreateWindowExW(extendedStyle, L"GhostShellSpike",
                                      L"Ghost shell spike", style, x, y, width, height, nullptr, nullptr,
                                      GetModuleHandleW(nullptr), nullptr);
        if (window != nullptr)
        {
            // As TabWindow::DisableTransitions: no show or hide animation.
            BOOL isDisabled = TRUE;
            DwmSetWindowAttribute(window, DWMWA_TRANSITIONS_FORCEDISABLED, &isDisabled, sizeof(isDisabled));
            if (g_ownsCaption)
            {
                SetWindowPos(window, nullptr, 0, 0, 0, 0,
                             SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER |
                                 SWP_NOACTIVATE);
            }
            if (isVisible)
            {
                SetWindowPos(window, HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
            }
        }
        return window;
    }

    void SetCloaked(HWND window, bool isCloaked)
    {
        BOOL value = isCloaked ? TRUE : FALSE;
        DwmSetWindowAttribute(window, DWMWA_CLOAK, &value, sizeof(value));
    }

    void RaiseWithoutFocus(HWND window, bool alsoShow)
    {
        SetWindowPos(window, HWND_TOP, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | (alsoShow ? SWP_SHOWWINDOW : 0));
    }

    bool MakeDevice(ID3D11Device** outDevice, ID3D11DeviceContext** outContext, char* outAdapter, size_t adapterSize)
    {
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        HRESULT result = D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                           nullptr, 0, D3D11_SDK_VERSION, outDevice, &level, outContext);
        if (FAILED(result))
        {
            return false;
        }
        IDXGIDevice* dxgiDevice = nullptr;
        if (outAdapter != nullptr && SUCCEEDED((*outDevice)->QueryInterface(__uuidof(IDXGIDevice),
                                                                           reinterpret_cast<void**>(&dxgiDevice))))
        {
            IDXGIAdapter* adapter = nullptr;
            if (SUCCEEDED(dxgiDevice->GetAdapter(&adapter)))
            {
                DXGI_ADAPTER_DESC description = {};
                adapter->GetDesc(&description);
                WideCharToMultiByte(CP_UTF8, 0, description.Description, -1, outAdapter,
                                    static_cast<int>(adapterSize), nullptr, nullptr);
                adapter->Release();
            }
            dxgiDevice->Release();
        }
        return true;
    }

    // One of a tab's textures: Direct3D's, shared, and drawn into by OpenGL.
    struct ProducedTexture
    {
        ID3D11Texture2D* texture = nullptr;
        HANDLE sharedHandle = nullptr;
        GLuint glTexture = 0;
        GLuint framebuffer = 0;
        HANDLE interopObject = nullptr;
    };

    void ReleaseProduced(HANDLE interopDevice, ProducedTexture& produced)
    {
        if (produced.framebuffer != 0)
        {
            glDeleteFramebuffers(1, &produced.framebuffer);
        }
        if (produced.interopObject != nullptr)
        {
            wglDXUnregisterObjectNV(interopDevice, produced.interopObject);
        }
        if (produced.glTexture != 0)
        {
            glDeleteTextures(1, &produced.glTexture);
        }
        if (produced.texture != nullptr)
        {
            produced.texture->Release();
        }
        produced = ProducedTexture();
    }

    bool MakeProduced(ID3D11Device* device, HANDLE interopDevice, int width, int height, ProducedTexture& outProduced,
                      std::string& outFailure)
    {
        D3D11_TEXTURE2D_DESC description = {};
        description.Width = static_cast<UINT>(width);
        description.Height = static_cast<UINT>(height);
        description.MipLevels = 1;
        description.ArraySize = 1;
        description.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        description.SampleDesc.Count = 1;
        description.Usage = D3D11_USAGE_DEFAULT;
        description.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        description.MiscFlags = D3D11_RESOURCE_MISC_SHARED;
        if (FAILED(device->CreateTexture2D(&description, nullptr, &outProduced.texture)))
        {
            outFailure = "CreateTexture2D failed";
            return false;
        }
        IDXGIResource* resource = nullptr;
        if (FAILED(outProduced.texture->QueryInterface(__uuidof(IDXGIResource), reinterpret_cast<void**>(&resource))) ||
            FAILED(resource->GetSharedHandle(&outProduced.sharedHandle)))
        {
            outFailure = "GetSharedHandle failed";
            return false;
        }
        resource->Release();
        glGenTextures(1, &outProduced.glTexture);
        outProduced.interopObject =
            wglDXRegisterObjectNV(interopDevice, outProduced.texture, outProduced.glTexture, GL_TEXTURE_2D,
                                  kAccessReadWrite);
        if (outProduced.interopObject == nullptr)
        {
            outFailure = "wglDXRegisterObjectNV failed, error " + std::to_string(GetLastError());
            return false;
        }
        glGenFramebuffers(1, &outProduced.framebuffer);
        wglDXLockObjectsNV(interopDevice, 1, &outProduced.interopObject);
        glBindFramebuffer(kFramebuffer, outProduced.framebuffer);
        glFramebufferTexture2D(kFramebuffer, kColorAttachment0, GL_TEXTURE_2D, outProduced.glTexture, 0);
        GLenum status = glCheckFramebufferStatus(kFramebuffer);
        glBindFramebuffer(kFramebuffer, 0);
        wglDXUnlockObjectsNV(interopDevice, 1, &outProduced.interopObject);
        if (status != kFramebufferComplete)
        {
            outFailure = "framebuffer incomplete";
            return false;
        }
        return true;
    }

    // A tab's texture as the shell holds it: opened by its handle, read by
    // OpenGL.
    struct ConsumedTexture
    {
        ID3D11Texture2D* texture = nullptr;
        GLuint glTexture = 0;
        GLuint framebuffer = 0;
        HANDLE interopObject = nullptr;
    };

    void ReleaseConsumed(HANDLE interopDevice, ConsumedTexture& consumed)
    {
        if (consumed.framebuffer != 0)
        {
            glDeleteFramebuffers(1, &consumed.framebuffer);
        }
        if (consumed.interopObject != nullptr)
        {
            wglDXUnregisterObjectNV(interopDevice, consumed.interopObject);
        }
        if (consumed.glTexture != 0)
        {
            glDeleteTextures(1, &consumed.glTexture);
        }
        if (consumed.texture != nullptr)
        {
            consumed.texture->Release();
        }
        consumed = ConsumedTexture();
    }

    bool MakeConsumed(ID3D11Device* device, HANDLE interopDevice, HANDLE sharedHandle, ConsumedTexture& outConsumed)
    {
        if (FAILED(device->OpenSharedResource(sharedHandle, __uuidof(ID3D11Texture2D),
                                              reinterpret_cast<void**>(&outConsumed.texture))))
        {
            return false;
        }
        glGenTextures(1, &outConsumed.glTexture);
        outConsumed.interopObject =
            wglDXRegisterObjectNV(interopDevice, outConsumed.texture, outConsumed.glTexture, GL_TEXTURE_2D,
                                  kAccessReadOnly);
        if (outConsumed.interopObject == nullptr)
        {
            return false;
        }
        glGenFramebuffers(1, &outConsumed.framebuffer);
        wglDXLockObjectsNV(interopDevice, 1, &outConsumed.interopObject);
        glBindFramebuffer(kReadFramebuffer, outConsumed.framebuffer);
        glFramebufferTexture2D(kReadFramebuffer, kColorAttachment0, GL_TEXTURE_2D, outConsumed.glTexture, 0);
        glBindFramebuffer(kReadFramebuffer, 0);
        wglDXUnlockObjectsNV(interopDevice, 1, &outConsumed.interopObject);
        return true;
    }

    void Fail(SharedBlock* block, const std::string& reason)
    {
        std::snprintf(block->failure, sizeof(block->failure), "%s", reason.c_str());
        InterlockedExchange(&block->hasFailed, 1);
    }

    // ------------------------------------------------------------------
    // A worker: one tab's process.
    // ------------------------------------------------------------------

    struct WorkerArguments
    {
        Mode mode = Mode::Shell;
        std::wstring mappingName;
        int index = 0;
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        HWND host = nullptr;
        DWORD controllerProcessId = 0;
        int revealFrames = 2;
        // Milliseconds of work before each frame is drawn: an editor's frame
        // is not free.
        int workMilliseconds = 0;
        // Shown as TabWindow::Show does: activated and brought to the front.
        bool activates = false;
        // A shown window says so at once, before the frame it draws next has
        // been swapped, so the other hides while this one has shown nothing.
        bool hidesEarly = false;
        // Milliseconds a window waits, once shown, before the frame it draws
        // next: what the system makes of a window shown and not drawn since.
        int lateFrameMilliseconds = 0;
        // A tab with no window shown paces itself by DwmFlush rather than by
        // the swap of its hidden window.
        bool pacesByCompositor = false;
    };

    void Work(int milliseconds)
    {
        LONGLONG start = Ticks();
        while (Milliseconds(Ticks() - start) < milliseconds)
        {
        }
    }

    void ShowAsTab(HWND window, bool activates)
    {
        if (activates)
        {
            ShowWindow(window, SW_SHOWNORMAL);
            SetForegroundWindow(window);
            BringWindowToTop(window);
        }
        else
        {
            RaiseWithoutFocus(window, true);
        }
    }

    int RunTabWorker(const WorkerArguments& arguments, SharedBlock* block, HANDLE controller, HANDLE frameEvent)
    {
        // A window never shown, which the context needs.
        HWND window = MakeTopLevelWindow(0, 0, 64, 64, false, false);
        GlWindow glWindow;
        std::string failure;
        if (!MakeGlContext(window, glWindow, failure))
        {
            Fail(block, failure);
            return 1;
        }
        std::snprintf(block->renderer, sizeof(block->renderer), "%s",
                      reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
        if (!glWindow.hasInterop)
        {
            Fail(block, "WGL_NV_DX_interop2 is not offered");
            return 1;
        }
        ID3D11Device* device = nullptr;
        ID3D11DeviceContext* deviceContext = nullptr;
        if (!MakeDevice(&device, &deviceContext, block->adapter, sizeof(block->adapter)))
        {
            Fail(block, "D3D11CreateDevice failed");
            return 1;
        }
        HANDLE interopDevice = wglDXOpenDeviceNV(device);
        if (interopDevice == nullptr)
        {
            Fail(block, "wglDXOpenDeviceNV failed, error " + std::to_string(GetLastError()));
            return 1;
        }

        ProducedTexture textures[kTextureCount];
        int width = arguments.width;
        int height = arguments.height;
        int generation = 0;
        int latest = -1;
        LONGLONG frame = 0;
        LONG handledSerial = 0;
        bool needsTextures = true;
        int colorIndex = arguments.index;
        bool isMarkPending = false;
        LONG markSerial = 0;
        while (WaitForSingleObject(controller, 0) == WAIT_TIMEOUT)
        {
            PumpMessages();
            LONG serial = block->commandSerial;
            if (serial != handledSerial)
            {
                handledSerial = serial;
                LONG command = block->command;
                if (command == CommandQuit)
                {
                    break;
                }
                if (command == CommandMark)
                {
                    // The other colour from the next frame on, answered once
                    // that frame is published.
                    colorIndex = (colorIndex + 2) % kMaxWorkers;
                    isMarkPending = true;
                    markSerial = serial;
                    continue;
                }
                if (command == CommandHang)
                {
                    // A behaviour that does not return.
                    Sleep(static_cast<DWORD>(block->commandArgument));
                }
                if (command == CommandResize)
                {
                    width = block->wantedWidth;
                    height = block->wantedHeight;
                    needsTextures = true;
                }
                InterlockedExchange(&block->acknowledgedSerial, serial);
            }
            if (needsTextures)
            {
                // The old ones are let go here; the shell keeps its own
                // references to them until it has opened the new ones.
                for (ProducedTexture& produced : textures)
                {
                    ReleaseProduced(interopDevice, produced);
                }
                for (ProducedTexture& produced : textures)
                {
                    if (!MakeProduced(device, interopDevice, width, height, produced, failure))
                    {
                        Fail(block, failure);
                        return 1;
                    }
                }
                generation++;
                latest = -1;
                needsTextures = false;
            }

            Work(arguments.workMilliseconds);
            int back = (latest + 1) % kTextureCount;
            wglDXLockObjectsNV(interopDevice, 1, &textures[back].interopObject);
            glBindFramebuffer(kFramebuffer, textures[back].framebuffer);
            DrawPicture(width, height, colorIndex, frame);
            glBindFramebuffer(kFramebuffer, 0);
            wglDXUnlockObjectsNV(interopDevice, 1, &textures[back].interopObject);
            // Handed to the GPU before anyone is told the frame is there.
            deviceContext->Flush();
            if (isMarkPending)
            {
                block->markTicks = Ticks();
            }

            latest = back;
            frame++;
            InterlockedIncrement(&block->sequence);
            block->generation = generation;
            block->width = width;
            block->height = height;
            for (int index = 0; index < kTextureCount; index++)
            {
                block->textureHandles[index] = reinterpret_cast<LONGLONG>(textures[index].sharedHandle);
            }
            block->latest = latest;
            block->frameCounter = frame;
            block->publishTicks = Ticks();
            InterlockedIncrement(&block->sequence);
            InterlockedExchange(&block->isReady, 1);
            SetEvent(frameEvent);
            if (isMarkPending)
            {
                isMarkPending = false;
                InterlockedExchange(&block->acknowledgedSerial, markSerial);
            }

            // The pace. No window of this process is shown: the swap of its
            // hidden one still waits for the display (editor-tabs.md M0), and
            // is what a hidden editor's loop is paced by today; the other way
            // is the compositor's own flush.
            if (arguments.pacesByCompositor)
            {
                DwmFlush();
            }
            else
            {
                SwapBuffers(glWindow.deviceContext);
            }
        }
        return 0;
    }

    int RunWindowWorker(const WorkerArguments& arguments, SharedBlock* block, HANDLE controller)
    {
        HWND window = nullptr;
        if (arguments.mode == Mode::Child)
        {
            window = CreateWindowExW(0, L"GhostShellSpike", L"", WS_CHILD | WS_VISIBLE | WS_CLIPSIBLINGS, 0, 0,
                                     arguments.width, arguments.height, arguments.host, nullptr,
                                     GetModuleHandleW(nullptr), nullptr);
        }
        else
        {
            window = MakeTopLevelWindow(arguments.x, arguments.y, arguments.width, arguments.height, false, false);
        }
        if (window == nullptr)
        {
            Fail(block, "CreateWindowEx failed, error " + std::to_string(GetLastError()));
            return 1;
        }
        GlWindow glWindow;
        std::string failure;
        if (!MakeGlContext(window, glWindow, failure))
        {
            Fail(block, failure);
            return 1;
        }
        std::snprintf(block->renderer, sizeof(block->renderer), "%s",
                      reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
        block->windowHandle = reinterpret_cast<LONGLONG>(window);
        if (arguments.mode == Mode::Cloak)
        {
            // Always shown, and out of sight until its cloak is lifted.
            SetCloaked(window, true);
            RaiseWithoutFocus(window, true);
        }

        RECT client = {};
        GetClientRect(window, &client);
        int clientWidth = client.right - client.left;
        int clientHeight = client.bottom - client.top;

        LONGLONG frame = 0;
        LONG handledSerial = 0;
        int colorIndex = arguments.index;
        bool isMarkPending = false;
        auto drawAndSwap = [&]()
        {
            Work(arguments.workMilliseconds);
            DrawPicture(clientWidth, clientHeight, colorIndex, frame);
            if (isMarkPending)
            {
                isMarkPending = false;
                block->markTicks = Ticks();
            }
            SwapBuffers(glWindow.deviceContext);
            frame++;
            block->frameCounter = frame;
            block->publishTicks = Ticks();
        };
        while (WaitForSingleObject(controller, 0) == WAIT_TIMEOUT)
        {
            PumpMessages();
            LONG serial = block->commandSerial;
            if (serial != handledSerial)
            {
                handledSerial = serial;
                LONG command = block->command;
                if (command == CommandQuit)
                {
                    break;
                }
                if (command == CommandShow)
                {
                    // editor-tabs.md M3: a frame drawn hidden, then shown.
                    drawAndSwap();
                    ShowAsTab(window, arguments.activates);
                    if (arguments.hidesEarly)
                    {
                        InterlockedExchange(&block->acknowledgedSerial, serial);
                    }
                    if (arguments.lateFrameMilliseconds > 0)
                    {
                        Sleep(static_cast<DWORD>(arguments.lateFrameMilliseconds));
                    }
                    drawAndSwap();
                }
                else if (command == CommandHide)
                {
                    ShowWindow(window, SW_HIDE);
                }
                else if (command == CommandReveal)
                {
                    SetCloaked(window, true);
                    ShowAsTab(window, arguments.activates);
                    if (arguments.lateFrameMilliseconds > 0)
                    {
                        Sleep(static_cast<DWORD>(arguments.lateFrameMilliseconds));
                    }
                    for (int count = 0; count < arguments.revealFrames; count++)
                    {
                        drawAndSwap();
                    }
                    SetCloaked(window, false);
                    drawAndSwap();
                }
                else if (command == CommandUncloak)
                {
                    drawAndSwap();
                    RaiseWithoutFocus(window, false);
                    SetCloaked(window, false);
                    if (arguments.activates)
                    {
                        SetForegroundWindow(window);
                    }
                    drawAndSwap();
                }
                else if (command == CommandCloak)
                {
                    SetCloaked(window, true);
                }
                else if (command == CommandRaise)
                {
                    drawAndSwap();
                    RaiseWithoutFocus(window, false);
                    drawAndSwap();
                }
                else if (command == CommandHang)
                {
                    Sleep(static_cast<DWORD>(block->commandArgument));
                }
                else if (command == CommandMark)
                {
                    colorIndex = (colorIndex + 2) % kMaxWorkers;
                    isMarkPending = true;
                    drawAndSwap();
                }
                InterlockedExchange(&block->acknowledgedSerial, serial);
            }
            drawAndSwap();
            InterlockedExchange(&block->isReady, 1);
        }
        return 0;
    }

    // ------------------------------------------------------------------
    // The controller.
    // ------------------------------------------------------------------

    struct Sample
    {
        LONGLONG ticks = 0;
        int red = 0;
        int green = 0;
        int blue = 0;
    };

    // Reads a patch of the screen as fast as it can, until told to stop.
    class ScreenSampler
    {
    public:
        void Start(int x, int y)
        {
            patchX = x;
            patchY = y;
            isRunning.store(true);
            thread = std::thread([this]() { Run(); });
        }

        void Stop()
        {
            isRunning.store(false);
            if (thread.joinable())
            {
                thread.join();
            }
        }

        std::vector<Sample> samples;

    private:
        void Run()
        {
            HDC screen = GetDC(nullptr);
            HDC memory = CreateCompatibleDC(screen);
            BITMAPINFO information = {};
            information.bmiHeader.biSize = sizeof(information.bmiHeader);
            information.bmiHeader.biWidth = kPatchSize;
            information.bmiHeader.biHeight = -kPatchSize;
            information.bmiHeader.biPlanes = 1;
            information.bmiHeader.biBitCount = 32;
            information.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            HBITMAP bitmap = CreateDIBSection(screen, &information, DIB_RGB_COLORS, &bits, nullptr, 0);
            HGDIOBJ previous = SelectObject(memory, bitmap);
            samples.reserve(200000);
            while (isRunning.load())
            {
                BitBlt(memory, 0, 0, kPatchSize, kPatchSize, screen, patchX, patchY, SRCCOPY);
                GdiFlush();
                const unsigned char* bytes = static_cast<const unsigned char*>(bits);
                long long sums[3] = {0, 0, 0};
                for (int pixel = 0; pixel < kPatchSize * kPatchSize; pixel++)
                {
                    sums[0] += bytes[pixel * 4 + 0];
                    sums[1] += bytes[pixel * 4 + 1];
                    sums[2] += bytes[pixel * 4 + 2];
                }
                Sample sample;
                sample.ticks = Ticks();
                int count = kPatchSize * kPatchSize;
                sample.blue = static_cast<int>(sums[0] / count);
                sample.green = static_cast<int>(sums[1] / count);
                sample.red = static_cast<int>(sums[2] / count);
                samples.push_back(sample);
            }
            SelectObject(memory, previous);
            DeleteObject(bitmap);
            DeleteDC(memory);
            ReleaseDC(nullptr, screen);
        }

        int patchX = 0;
        int patchY = 0;
        std::atomic<bool> isRunning{false};
        std::thread thread;
    };

    int TabOfColor(const Sample& sample, int tabCount)
    {
        for (int index = 0; index < tabCount; index++)
        {
            const Color& color = kTabColors[index];
            if (std::abs(sample.red - color.red) <= 6 && std::abs(sample.green - color.green) <= 6 &&
                std::abs(sample.blue - color.blue) <= 6)
            {
                return index;
            }
        }
        return -1;
    }

    struct Worker
    {
        HANDLE mapping = nullptr;
        SharedBlock* block = nullptr;
        HANDLE process = nullptr;
        HANDLE frameEvent = nullptr;
        DWORD processId = 0;
        LONG serial = 0;
        bool isAlive = false;
    };

    struct Options
    {
        Mode mode = Mode::Shell;
        int switches = 40;
        int intervalMilliseconds = 350;
        int tabs = 2;
        int revealFrames = 2;
        int deadlineMilliseconds = 0;
        int x = 1260;
        int y = 20;
        int width = 1280;
        int height = 751;
        bool testsHang = false;
        bool testsKill = false;
        bool testsResize = false;
        bool isFramed = false;
        bool ownsCaption = false;
        bool activates = false;
        bool hidesEarly = false;
        bool pacesByCompositor = false;
        int lateFrameMilliseconds = 0;
        int workMilliseconds = 0;
        int marks = 0;
    };

    const wchar_t* ModeName(Mode mode)
    {
        switch (mode)
        {
        case Mode::Shell:
            return L"shell";
        case Mode::Peer:
            return L"peer";
        case Mode::Reveal:
            return L"reveal";
        case Mode::Cloak:
            return L"cloak";
        default:
            return L"child";
        }
    }

    bool ParseMode(const std::wstring& text, Mode& outMode)
    {
        const Mode modes[] = {Mode::Shell, Mode::Peer, Mode::Reveal, Mode::Cloak, Mode::Child};
        for (Mode mode : modes)
        {
            if (text == ModeName(mode))
            {
                outMode = mode;
                return true;
            }
        }
        return false;
    }

    bool StartWorker(const Options& options, int index, HWND host, Worker& outWorker)
    {
        wchar_t mappingName[128];
        swprintf_s(mappingName, L"Local\\GhostShellSpike-%lu-%d", GetCurrentProcessId(), index);
        outWorker.mapping = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(SharedBlock),
                                               mappingName);
        if (outWorker.mapping == nullptr)
        {
            return false;
        }
        outWorker.block = static_cast<SharedBlock*>(
            MapViewOfFile(outWorker.mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedBlock)));
        std::memset(outWorker.block, 0, sizeof(SharedBlock));
        std::wstring eventName = std::wstring(mappingName) + L"-frame";
        outWorker.frameEvent = CreateEventW(nullptr, FALSE, FALSE, eventName.c_str());

        wchar_t executable[MAX_PATH];
        GetModuleFileNameW(nullptr, executable, MAX_PATH);
        wchar_t commandLine[1024];
        swprintf_s(commandLine, L"\"%s\" worker %s %s %d %d %d %d %d %llu %lu %d %d %d %d %d", executable,
                   ModeName(options.mode), mappingName, index, options.x, options.y, options.width, options.height,
                   static_cast<unsigned long long>(reinterpret_cast<ULONG_PTR>(host)), GetCurrentProcessId(),
                   options.revealFrames, options.workMilliseconds,
                   options.isFramed ? (options.ownsCaption ? 2 : 1) : 0,
                   (options.activates ? 1 : 0) | (options.hidesEarly ? 2 : 0) | (options.pacesByCompositor ? 4 : 0),
                   options.lateFrameMilliseconds);
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION information = {};
        if (!CreateProcessW(nullptr, commandLine, nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &information))
        {
            return false;
        }
        CloseHandle(information.hThread);
        outWorker.process = information.hProcess;
        outWorker.processId = information.dwProcessId;
        outWorker.isAlive = true;
        return true;
    }

    bool WaitUntilReady(Worker& worker, int timeoutMilliseconds)
    {
        LONGLONG start = Ticks();
        while (Milliseconds(Ticks() - start) < timeoutMilliseconds)
        {
            PumpMessages();
            if (worker.block->isReady != 0)
            {
                return true;
            }
            if (worker.block->hasFailed != 0 || WaitForSingleObject(worker.process, 0) != WAIT_TIMEOUT)
            {
                return false;
            }
            Sleep(2);
        }
        return false;
    }

    void SendCommand(Worker& worker, Command command, LONG argument = 0)
    {
        worker.block->command = command;
        worker.block->commandArgument = argument;
        worker.serial = InterlockedIncrement(&worker.block->commandSerial);
    }

    bool WaitAcknowledged(Worker& worker, int timeoutMilliseconds)
    {
        LONGLONG start = Ticks();
        while (Milliseconds(Ticks() - start) < timeoutMilliseconds)
        {
            PumpMessages();
            if (worker.block->acknowledgedSerial == worker.serial)
            {
                return true;
            }
            Sleep(0);
        }
        return false;
    }

    double ProcessSeconds(HANDLE process)
    {
        FILETIME creation;
        FILETIME exited;
        FILETIME kernel;
        FILETIME user;
        if (!GetProcessTimes(process, &creation, &exited, &kernel, &user))
        {
            return 0.0;
        }
        ULARGE_INTEGER kernelTime;
        kernelTime.LowPart = kernel.dwLowDateTime;
        kernelTime.HighPart = kernel.dwHighDateTime;
        ULARGE_INTEGER userTime;
        userTime.LowPart = user.dwLowDateTime;
        userTime.HighPart = user.dwHighDateTime;
        return static_cast<double>(kernelTime.QuadPart + userTime.QuadPart) / 1.0e7;
    }

    double Percentile(std::vector<double> values, double fraction)
    {
        if (values.empty())
        {
            return 0.0;
        }
        std::sort(values.begin(), values.end());
        size_t index = static_cast<size_t>(std::floor(fraction * static_cast<double>(values.size() - 1) + 0.5));
        return values[std::min(index, values.size() - 1)];
    }

    struct SwitchEvent
    {
        LONGLONG requestTicks = 0;
        LONGLONG doneTicks = 0;
        int target = 0;
    };

    // A stretch of the run watched for something other than switching.
    struct Watch
    {
        std::string name;
        LONGLONG startTicks = 0;
        LONGLONG endTicks = 0;
        int shellFrames = 0;
        double longestIntervalMilliseconds = 0.0;
        double note = 0.0;
    };

    // The shell's own half: the window, and each tab's textures opened.
    struct Shell
    {
        GlWindow glWindow;
        ID3D11Device* device = nullptr;
        ID3D11DeviceContext* deviceContext = nullptr;
        HANDLE interopDevice = nullptr;
        ConsumedTexture textures[kMaxWorkers][kTextureCount];
        int openedGeneration[kMaxWorkers] = {0, 0, 0, 0};
        int textureWidth[kMaxWorkers] = {0, 0, 0, 0};
        int textureHeight[kMaxWorkers] = {0, 0, 0, 0};
        LONGLONG frame = 0;
        std::vector<double> addedLatency;
        std::vector<double> intervals;
        std::vector<double> compositeMilliseconds;
        LONGLONG lastSwapTicks = 0;
        LONGLONG lastCounter[kMaxWorkers] = {0, 0, 0, 0};
        int lastFront = -1;
        int repeatedFrames = 0;
        int skippedFrames = 0;
        int presentedFrames = 0;
    };

    struct Published
    {
        int generation = 0;
        int width = 0;
        int height = 0;
        int latest = -1;
        LONGLONG frameCounter = 0;
        LONGLONG publishTicks = 0;
        HANDLE handles[kTextureCount] = {nullptr, nullptr, nullptr};
    };

    Published ReadPublished(const SharedBlock* block)
    {
        Published published;
        for (int attempt = 0; attempt < 1000; attempt++)
        {
            LONG before = block->sequence;
            if ((before & 1) != 0)
            {
                continue;
            }
            published.generation = block->generation;
            published.width = block->width;
            published.height = block->height;
            published.latest = block->latest;
            published.frameCounter = block->frameCounter;
            published.publishTicks = block->publishTicks;
            for (int index = 0; index < kTextureCount; index++)
            {
                published.handles[index] = reinterpret_cast<HANDLE>(block->textureHandles[index]);
            }
            if (block->sequence == before)
            {
                break;
            }
        }
        return published;
    }

    // One frame of the shell: the front tab's latest picture, its own strip
    // over it, and the swap. `countsFrame` is false while nothing is measured.
    void ShellFrame(Shell& shell, std::vector<Worker>& workers, int front, const Options& options, bool countsFrame)
    {
        Worker& worker = workers[front];
        if (options.deadlineMilliseconds > 0 && worker.isAlive)
        {
            // Chrome's deadline in small: wait a moment for the frame the tab
            // is drawing now rather than show the one before it.
            ResetEvent(worker.frameEvent);
            WaitForSingleObject(worker.frameEvent, static_cast<DWORD>(options.deadlineMilliseconds));
        }
        LONGLONG compositeStart = Ticks();
        Published published = ReadPublished(worker.block);
        if (published.generation != shell.openedGeneration[front] && published.latest >= 0)
        {
            for (ConsumedTexture& consumed : shell.textures[front])
            {
                ReleaseConsumed(shell.interopDevice, consumed);
            }
            bool isOpened = true;
            for (int index = 0; index < kTextureCount; index++)
            {
                isOpened = MakeConsumed(shell.device, shell.interopDevice, published.handles[index],
                                        shell.textures[front][index]) &&
                           isOpened;
            }
            if (isOpened)
            {
                shell.openedGeneration[front] = published.generation;
                shell.textureWidth[front] = published.width;
                shell.textureHeight[front] = published.height;
            }
        }
        glBindFramebuffer(kFramebuffer, 0);
        glViewport(0, 0, options.width, options.height);
        if (shell.openedGeneration[front] == published.generation && published.latest >= 0)
        {
            ConsumedTexture& consumed = shell.textures[front][published.latest];
            wglDXLockObjectsNV(shell.interopDevice, 1, &consumed.interopObject);
            glBindFramebuffer(kReadFramebuffer, consumed.framebuffer);
            glBindFramebuffer(kDrawFramebuffer, 0);
            glBlitFramebuffer(0, 0, shell.textureWidth[front], shell.textureHeight[front], 0, 0, options.width,
                              options.height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(kReadFramebuffer, 0);
            wglDXUnlockObjectsNV(shell.interopDevice, 1, &consumed.interopObject);
        }
        // The shell's own strip, with a mark that moves while the shell lives.
        ClearRectangle(0, options.height - kStripHeight, options.width, kStripHeight, kStripColor);
        int travel = std::max(1, options.width - 20);
        ClearRectangle(static_cast<int>((shell.frame * 4) % travel), options.height - kStripHeight + 10, 14, 14,
                       kBarColor);
        LONGLONG compositeEnd = Ticks();
        SwapBuffers(shell.glWindow.deviceContext);
        // The driver may give the swap back at once and wait for the display
        // in whatever is asked next: taken here, so the next frame reads the
        // tab's latest picture after the wait, not before it.
        glFinish();
        LONGLONG afterSwap = Ticks();
        shell.frame++;
        if (countsFrame)
        {
            shell.presentedFrames++;
            shell.compositeMilliseconds.push_back(Milliseconds(compositeEnd - compositeStart));
            if (shell.lastSwapTicks != 0)
            {
                shell.intervals.push_back(Milliseconds(afterSwap - shell.lastSwapTicks));
            }
            if (published.frameCounter > 0 && worker.isAlive)
            {
                shell.addedLatency.push_back(Milliseconds(afterSwap - published.publishTicks));
                // Only against the frame before it of the same tab: the first
                // frame after a switch is neither a repeat nor a skip.
                if (shell.lastCounter[front] != 0 && shell.lastFront == front)
                {
                    LONGLONG advance = published.frameCounter - shell.lastCounter[front];
                    if (advance == 0)
                    {
                        shell.repeatedFrames++;
                    }
                    else if (advance > 1)
                    {
                        shell.skippedFrames += static_cast<int>(advance - 1);
                    }
                }
            }
        }
        shell.lastCounter[front] = published.frameCounter;
        shell.lastFront = front;
        shell.lastSwapTicks = afterSwap;
    }

    int RunController(const Options& options)
    {
        RegisterWindowClass();
        g_isFramed = options.isFramed;
        g_ownsCaption = options.ownsCaption;
        g_activates = options.activates;
        bool isShell = options.mode == Mode::Shell;
        HWND host = nullptr;
        Shell shell;
        char shellRenderer[128] = "";
        char shellAdapter[128] = "";
        if (isShell)
        {
            host = MakeTopLevelWindow(options.x, options.y, options.width, options.height, true, false);
            std::string failure;
            if (!MakeGlContext(host, shell.glWindow, failure) || !shell.glWindow.hasInterop ||
                !MakeDevice(&shell.device, &shell.deviceContext, shellAdapter, sizeof(shellAdapter)))
            {
                std::printf("{\"mode\": \"shell\", \"error\": \"the shell could not start: %s\"}\n", failure.c_str());
                return 1;
            }
            std::snprintf(shellRenderer, sizeof(shellRenderer), "%s",
                          reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
            shell.interopDevice = wglDXOpenDeviceNV(shell.device);
        }
        else if (options.mode == Mode::Child)
        {
            host = MakeTopLevelWindow(options.x, options.y, options.width, options.height, true, true);
        }

        std::vector<Worker> workers(static_cast<size_t>(options.tabs));
        for (int index = 0; index < options.tabs; index++)
        {
            if (!StartWorker(options, index, host, workers[index]) || !WaitUntilReady(workers[index], 10000))
            {
                std::printf("{\"mode\": \"%ls\", \"error\": \"worker %d did not start: %s\"}\n", ModeName(options.mode),
                            index, workers[index].block != nullptr ? workers[index].block->failure : "");
                for (Worker& worker : workers)
                {
                    if (worker.process != nullptr)
                    {
                        TerminateProcess(worker.process, 1);
                    }
                }
                return 1;
            }
        }

        // The first tab in front, each mode's own way.
        int front = 0;
        if (options.mode == Mode::Peer)
        {
            SendCommand(workers[0], CommandShow);
            WaitAcknowledged(workers[0], 2000);
        }
        else if (options.mode == Mode::Reveal)
        {
            SendCommand(workers[0], CommandReveal);
            WaitAcknowledged(workers[0], 2000);
        }
        else if (options.mode == Mode::Cloak)
        {
            SendCommand(workers[0], CommandUncloak);
            WaitAcknowledged(workers[0], 2000);
        }
        else if (options.mode == Mode::Child)
        {
            SendCommand(workers[0], CommandRaise);
            WaitAcknowledged(workers[0], 2000);
        }

        // Settle, then measure.
        LONGLONG settleStart = Ticks();
        while (Milliseconds(Ticks() - settleStart) < 700.0)
        {
            PumpMessages();
            if (isShell)
            {
                ShellFrame(shell, workers, front, options, false);
            }
            else
            {
                Sleep(1);
            }
        }

        ScreenSampler sampler;
        sampler.Start(options.x + options.width / 2, options.y + options.height / 2);
        double cpuAtStart[kMaxWorkers + 1] = {0.0, 0.0, 0.0, 0.0, 0.0};
        LONGLONG framesAtStart[kMaxWorkers] = {0, 0, 0, 0};
        for (int index = 0; index < options.tabs; index++)
        {
            cpuAtStart[index] = ProcessSeconds(workers[index].process);
            framesAtStart[index] = workers[index].block->frameCounter;
        }
        cpuAtStart[kMaxWorkers] = ProcessSeconds(GetCurrentProcess());
        LONGLONG measureStart = Ticks();

        std::vector<SwitchEvent> events;
        int failedHandovers = 0;
        LONGLONG nextSwitchTicks = Ticks() + (g_ticksPerSecond * options.intervalMilliseconds) / 1000;
        while (static_cast<int>(events.size()) < options.switches)
        {
            PumpMessages();
            if (Ticks() >= nextSwitchTicks)
            {
                int target = (front + 1) % options.tabs;
                SwitchEvent event;
                event.target = target;
                event.requestTicks = Ticks();
                if (isShell)
                {
                    // The whole of a switch: the shell draws another tab's
                    // texture from its next frame on.
                    front = target;
                }
                else
                {
                    Command show = CommandShow;
                    if (options.mode == Mode::Reveal)
                    {
                        show = CommandReveal;
                    }
                    else if (options.mode == Mode::Cloak)
                    {
                        show = CommandUncloak;
                    }
                    else if (options.mode == Mode::Child)
                    {
                        show = CommandRaise;
                    }
                    SendCommand(workers[target], show);
                    if (!WaitAcknowledged(workers[target], 2000))
                    {
                        failedHandovers++;
                    }
                    if (options.mode == Mode::Peer || options.mode == Mode::Reveal)
                    {
                        SendCommand(workers[front], CommandHide);
                        WaitAcknowledged(workers[front], 2000);
                    }
                    else if (options.mode == Mode::Cloak)
                    {
                        SendCommand(workers[front], CommandCloak);
                        WaitAcknowledged(workers[front], 2000);
                    }
                    front = target;
                }
                event.doneTicks = Ticks();
                events.push_back(event);
                nextSwitchTicks = Ticks() + (g_ticksPerSecond * options.intervalMilliseconds) / 1000;
            }
            if (isShell)
            {
                ShellFrame(shell, workers, front, options, true);
            }
            else
            {
                Sleep(1);
            }
        }
        // The last switch's tail.
        LONGLONG tailStart = Ticks();
        while (Milliseconds(Ticks() - tailStart) < options.intervalMilliseconds)
        {
            PumpMessages();
            if (isShell)
            {
                ShellFrame(shell, workers, front, options, true);
            }
            else
            {
                Sleep(1);
            }
        }
        LONGLONG measureEnd = Ticks();
        double measuredSeconds = Milliseconds(measureEnd - measureStart) / 1000.0;
        double cpuPercent[kMaxWorkers + 1] = {0.0, 0.0, 0.0, 0.0, 0.0};
        double framesPerSecond[kMaxWorkers] = {0.0, 0.0, 0.0, 0.0};
        for (int index = 0; index < options.tabs; index++)
        {
            cpuPercent[index] = (ProcessSeconds(workers[index].process) - cpuAtStart[index]) / measuredSeconds * 100.0;
            framesPerSecond[index] =
                static_cast<double>(workers[index].block->frameCounter - framesAtStart[index]) / measuredSeconds;
        }
        cpuPercent[kMaxWorkers] = (ProcessSeconds(GetCurrentProcess()) - cpuAtStart[kMaxWorkers]) / measuredSeconds *
                                  100.0;

        // From a frame drawn to that frame in what the compositor shows: the
        // front tab changes colour on command and says when that frame was
        // drawn, and the sampler says when it first saw the colour.
        struct Mark
        {
            LONGLONG drawnTicks = 0;
            int colorIndex = 0;
        };
        std::vector<Mark> marks;
        int markColor = front;
        for (int count = 0; count < options.marks; count++)
        {
            markColor = (markColor + 2) % kMaxWorkers;
            SendCommand(workers[front], CommandMark);
            LONGLONG markStart = Ticks();
            while (Milliseconds(Ticks() - markStart) < 250.0)
            {
                PumpMessages();
                if (isShell)
                {
                    ShellFrame(shell, workers, front, options, false);
                }
                else
                {
                    Sleep(1);
                }
            }
            if (workers[front].block->acknowledgedSerial == workers[front].serial)
            {
                Mark mark;
                mark.drawnTicks = workers[front].block->markTicks;
                mark.colorIndex = markColor;
                marks.push_back(mark);
            }
        }

        // What only a shell can be asked: its tabs hung, resized and killed
        // under it, while it goes on drawing.
        std::vector<Watch> watches;
        auto watchShell = [&](const std::string& name, double milliseconds)
        {
            Watch watch;
            watch.name = name;
            watch.startTicks = Ticks();
            LONGLONG previous = shell.lastSwapTicks;
            while (Milliseconds(Ticks() - watch.startTicks) < milliseconds)
            {
                PumpMessages();
                ShellFrame(shell, workers, front, options, false);
                watch.shellFrames++;
                watch.longestIntervalMilliseconds =
                    std::max(watch.longestIntervalMilliseconds, Milliseconds(shell.lastSwapTicks - previous));
                previous = shell.lastSwapTicks;
            }
            watch.endTicks = Ticks();
            return watch;
        };
        if (isShell && options.testsResize)
        {
            int smallerWidth = options.width * 3 / 4;
            int smallerHeight = options.height * 3 / 4;
            workers[front].block->wantedWidth = smallerWidth;
            workers[front].block->wantedHeight = smallerHeight;
            int generationBefore = shell.openedGeneration[front];
            SendCommand(workers[front], CommandResize);
            Watch watch;
            watch.name = "resize";
            watch.startTicks = Ticks();
            LONGLONG previous = shell.lastSwapTicks;
            while (Milliseconds(Ticks() - watch.startTicks) < 1000.0)
            {
                PumpMessages();
                ShellFrame(shell, workers, front, options, false);
                watch.shellFrames++;
                watch.longestIntervalMilliseconds =
                    std::max(watch.longestIntervalMilliseconds, Milliseconds(shell.lastSwapTicks - previous));
                previous = shell.lastSwapTicks;
                if (watch.note == 0.0 && shell.openedGeneration[front] != generationBefore)
                {
                    // From the request to the first frame of the new size shown.
                    watch.note = Milliseconds(shell.lastSwapTicks - watch.startTicks);
                }
            }
            watch.endTicks = Ticks();
            watches.push_back(watch);
        }
        if (isShell && options.testsHang)
        {
            SendCommand(workers[front], CommandHang, 2000);
            watches.push_back(watchShell("hang", 2500.0));
        }
        if (isShell && options.testsKill)
        {
            TerminateProcess(workers[front].process, 1);
            workers[front].isAlive = false;
            watches.push_back(watchShell("kill", 1000.0));
            // And on to a tab that lives.
            front = (front + 1) % options.tabs;
            watches.push_back(watchShell("after-kill", 500.0));
        }

        sampler.Stop();
        for (Worker& worker : workers)
        {
            if (worker.isAlive)
            {
                SendCommand(worker, CommandQuit);
            }
        }
        for (Worker& worker : workers)
        {
            if (WaitForSingleObject(worker.process, 2000) == WAIT_TIMEOUT)
            {
                TerminateProcess(worker.process, 1);
            }
        }

        // The count.
        const std::vector<Sample>& samples = sampler.samples;
        int foreignSamples = 0;
        int whiteSamples = 0;
        int switchesWithForeign = 0;
        std::vector<double> toScreen;
        std::vector<double> handover;
        std::string firstForeign;
        size_t cursor = 0;
        for (size_t eventIndex = 0; eventIndex < events.size(); eventIndex++)
        {
            const SwitchEvent& event = events[eventIndex];
            LONGLONG windowEnd = (eventIndex + 1 < events.size()) ? events[eventIndex + 1].requestTicks : measureEnd;
            bool hasForeign = false;
            bool hasSeenTarget = false;
            while (cursor < samples.size() && samples[cursor].ticks < event.requestTicks)
            {
                cursor++;
            }
            for (size_t index = cursor; index < samples.size() && samples[index].ticks < windowEnd; index++)
            {
                const Sample& sample = samples[index];
                int tab = TabOfColor(sample, kMaxWorkers);
                if (tab < 0)
                {
                    foreignSamples++;
                    hasForeign = true;
                    if (sample.red >= 250 && sample.green >= 250 && sample.blue >= 250)
                    {
                        whiteSamples++;
                    }
                    if (firstForeign.empty())
                    {
                        char text[64];
                        std::snprintf(text, sizeof(text), "[%d, %d, %d]", sample.red, sample.green, sample.blue);
                        firstForeign = text;
                    }
                }
                else if (tab == event.target && !hasSeenTarget)
                {
                    hasSeenTarget = true;
                    toScreen.push_back(Milliseconds(sample.ticks - event.requestTicks));
                }
            }
            if (hasForeign)
            {
                switchesWithForeign++;
            }
            handover.push_back(Milliseconds(event.doneTicks - event.requestTicks));
        }
        double sampleRate = samples.empty() ? 0.0 : static_cast<double>(samples.size()) /
                                                        (Milliseconds(samples.back().ticks - samples.front().ticks) /
                                                         1000.0);

        std::vector<double> drawnToComposed;
        size_t markCursor = 0;
        for (const Mark& mark : marks)
        {
            while (markCursor < samples.size() && samples[markCursor].ticks < mark.drawnTicks)
            {
                markCursor++;
            }
            for (size_t index = markCursor; index < samples.size(); index++)
            {
                if (TabOfColor(samples[index], kMaxWorkers) == mark.colorIndex)
                {
                    drawnToComposed.push_back(Milliseconds(samples[index].ticks - mark.drawnTicks));
                    break;
                }
            }
        }

        std::printf("{\"mode\": \"%ls\", \"tabs\": %d, \"switches\": %d, \"switchesWithFlash\": %d, "
                    "\"flashSamples\": %d, \"whiteSamples\": %d, \"firstFlashColor\": %s, "
                    "\"samplesPerSecond\": %.0f, \"failedHandovers\": %d, "
                    "\"requestToScreenMs\": {\"median\": %.1f, \"p95\": %.1f, \"max\": %.1f}, "
                    "\"handoverMs\": {\"median\": %.1f, \"p95\": %.1f}, "
                    "\"cpuPercentOfOneCore\": {\"tabs\": [",
                    ModeName(options.mode), options.tabs, static_cast<int>(events.size()), switchesWithForeign,
                    foreignSamples, whiteSamples, firstForeign.empty() ? "null" : firstForeign.c_str(), sampleRate,
                    failedHandovers, Percentile(toScreen, 0.5), Percentile(toScreen, 0.95), Percentile(toScreen, 1.0),
                    Percentile(handover, 0.5), Percentile(handover, 0.95));
        for (int index = 0; index < options.tabs; index++)
        {
            std::printf("%s%.2f", index > 0 ? ", " : "", cpuPercent[index]);
        }
        std::printf("], \"controller\": %.2f}, \"tabFramesPerSecond\": [", cpuPercent[kMaxWorkers]);
        for (int index = 0; index < options.tabs; index++)
        {
            std::printf("%s%.1f", index > 0 ? ", " : "", framesPerSecond[index]);
        }
        std::printf("]");
        if (!drawnToComposed.empty())
        {
            std::printf(", \"drawnToComposedMs\": {\"marks\": %d, \"min\": %.1f, \"median\": %.1f, \"p95\": %.1f, "
                        "\"max\": %.1f}",
                        static_cast<int>(drawnToComposed.size()), Percentile(drawnToComposed, 0.0),
                        Percentile(drawnToComposed, 0.5), Percentile(drawnToComposed, 0.95),
                        Percentile(drawnToComposed, 1.0));
        }
        if (isShell)
        {
            std::printf(", \"shell\": {\"renderer\": \"%s\", \"adapter\": \"%s\", \"tabRenderer\": \"%s\", "
                        "\"tabAdapter\": \"%s\", \"deadlineMs\": %d, \"frames\": %d, \"repeatedFrames\": %d, "
                        "\"skippedFrames\": %d, \"addedLatencyMs\": {\"median\": %.2f, \"p95\": %.2f, \"max\": %.2f}, "
                        "\"intervalMs\": {\"median\": %.2f, \"p99\": %.2f, \"max\": %.2f}, "
                        "\"compositeCpuMs\": {\"median\": %.3f, \"p99\": %.3f}}",
                        shellRenderer, shellAdapter, workers[0].block->renderer, workers[0].block->adapter,
                        options.deadlineMilliseconds, shell.presentedFrames, shell.repeatedFrames, shell.skippedFrames,
                        Percentile(shell.addedLatency, 0.5), Percentile(shell.addedLatency, 0.95),
                        Percentile(shell.addedLatency, 1.0), Percentile(shell.intervals, 0.5),
                        Percentile(shell.intervals, 0.99), Percentile(shell.intervals, 1.0),
                        Percentile(shell.compositeMilliseconds, 0.5), Percentile(shell.compositeMilliseconds, 0.99));
            std::printf(", \"watches\": [");
            for (size_t watchIndex = 0; watchIndex < watches.size(); watchIndex++)
            {
                const Watch& watch = watches[watchIndex];
                int watchedForeign = 0;
                for (const Sample& sample : samples)
                {
                    if (sample.ticks >= watch.startTicks && sample.ticks < watch.endTicks &&
                        TabOfColor(sample, kMaxWorkers) < 0)
                    {
                        watchedForeign++;
                    }
                }
                std::printf("%s{\"name\": \"%s\", \"shellFrames\": %d, \"longestIntervalMs\": %.1f, "
                            "\"flashSamples\": %d, \"note\": %.1f}",
                            watchIndex > 0 ? ", " : "", watch.name.c_str(), watch.shellFrames,
                            watch.longestIntervalMilliseconds, watchedForeign, watch.note);
            }
            std::printf("]");
        }
        std::printf("}\n");
        return 0;
    }
}

int wmain(int argumentCount, wchar_t** argumentValues)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    g_ticksPerSecond = frequency.QuadPart;

    if (argumentCount >= 16 && std::wstring(argumentValues[1]) == L"worker")
    {
        WorkerArguments arguments;
        ParseMode(argumentValues[2], arguments.mode);
        arguments.mappingName = argumentValues[3];
        arguments.index = _wtoi(argumentValues[4]);
        arguments.x = _wtoi(argumentValues[5]);
        arguments.y = _wtoi(argumentValues[6]);
        arguments.width = _wtoi(argumentValues[7]);
        arguments.height = _wtoi(argumentValues[8]);
        arguments.host = reinterpret_cast<HWND>(static_cast<ULONG_PTR>(_wcstoui64(argumentValues[9], nullptr, 10)));
        arguments.controllerProcessId = static_cast<DWORD>(_wtoi(argumentValues[10]));
        arguments.revealFrames = _wtoi(argumentValues[11]);
        arguments.workMilliseconds = _wtoi(argumentValues[12]);
        g_isFramed = _wtoi(argumentValues[13]) != 0;
        g_ownsCaption = _wtoi(argumentValues[13]) == 2;
        arguments.activates = (_wtoi(argumentValues[14]) & 1) != 0;
        arguments.hidesEarly = (_wtoi(argumentValues[14]) & 2) != 0;
        arguments.pacesByCompositor = (_wtoi(argumentValues[14]) & 4) != 0;
        arguments.lateFrameMilliseconds = _wtoi(argumentValues[15]);
        g_activates = arguments.activates;

        HANDLE mapping = OpenFileMappingW(FILE_MAP_ALL_ACCESS, FALSE, arguments.mappingName.c_str());
        if (mapping == nullptr)
        {
            return 1;
        }
        SharedBlock* block =
            static_cast<SharedBlock*>(MapViewOfFile(mapping, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedBlock)));
        HANDLE controller = OpenProcess(SYNCHRONIZE, FALSE, arguments.controllerProcessId);
        std::wstring eventName = arguments.mappingName + L"-frame";
        HANDLE frameEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, eventName.c_str());
        if (block == nullptr || controller == nullptr || frameEvent == nullptr)
        {
            return 1;
        }
        RegisterWindowClass();
        if (arguments.mode == Mode::Shell)
        {
            return RunTabWorker(arguments, block, controller, frameEvent);
        }
        return RunWindowWorker(arguments, block, controller);
    }

    Options options;
    if (argumentCount < 3 || std::wstring(argumentValues[1]) != L"measure" ||
        !ParseMode(argumentValues[2], options.mode))
    {
        std::printf("usage: editor-tabs-shell-spike measure <shell|peer|reveal|cloak|child> [--switches N] "
                    "[--interval MS] [--tabs N] [--frames N] [--deadline MS] [--rect X,Y,W,H] [--work MS] "
                    "[--framed] [--own-caption] [--activate] [--hide-early] [--late-frame MS] [--hang] [--kill] "
                    "[--resize]\n");
        return 2;
    }
    for (int index = 3; index < argumentCount; index++)
    {
        std::wstring name = argumentValues[index];
        const wchar_t* value = (index + 1 < argumentCount) ? argumentValues[index + 1] : L"";
        if (name == L"--switches")
        {
            options.switches = _wtoi(value);
            index++;
        }
        else if (name == L"--interval")
        {
            options.intervalMilliseconds = _wtoi(value);
            index++;
        }
        else if (name == L"--tabs")
        {
            options.tabs = std::min(kMaxWorkers, std::max(1, _wtoi(value)));
            index++;
        }
        else if (name == L"--frames")
        {
            options.revealFrames = _wtoi(value);
            index++;
        }
        else if (name == L"--deadline")
        {
            options.deadlineMilliseconds = _wtoi(value);
            index++;
        }
        else if (name == L"--rect")
        {
            swscanf_s(value, L"%d,%d,%d,%d", &options.x, &options.y, &options.width, &options.height);
            index++;
        }
        else if (name == L"--work")
        {
            options.workMilliseconds = _wtoi(value);
            index++;
        }
        else if (name == L"--framed")
        {
            options.isFramed = true;
        }
        else if (name == L"--own-caption")
        {
            options.isFramed = true;
            options.ownsCaption = true;
        }
        else if (name == L"--activate")
        {
            options.activates = true;
        }
        else if (name == L"--hide-early")
        {
            options.hidesEarly = true;
        }
        else if (name == L"--marks")
        {
            options.marks = _wtoi(value);
            index++;
        }
        else if (name == L"--pace-dwm")
        {
            options.pacesByCompositor = true;
        }
        else if (name == L"--late-frame")
        {
            options.lateFrameMilliseconds = _wtoi(value);
            index++;
        }
        else if (name == L"--hang")
        {
            options.testsHang = true;
        }
        else if (name == L"--kill")
        {
            options.testsKill = true;
        }
        else if (name == L"--resize")
        {
            options.testsResize = true;
        }
    }
    return RunController(options);
}
