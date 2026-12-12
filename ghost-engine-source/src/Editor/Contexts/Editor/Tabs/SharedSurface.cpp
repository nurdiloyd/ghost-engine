#include "Contexts/Editor/Tabs/SharedSurface.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d11.h>
#include <dxgi.h>
#pragma comment(lib, "d3d11.lib")
#endif

#include "Contexts/Services/LogService.h"

#include <glad/glad.h>
#include <GLFW/glfw3.h>

#ifdef _WIN32
namespace
{
    // WGL_NV_DX_interop's own numbers.
    constexpr GLenum kAccessReadOnly = 0x0000;
    constexpr GLenum kAccessReadWrite = 0x0001;

    using DxOpenDeviceFunction = HANDLE(WINAPI*)(void*);
    using DxCloseDeviceFunction = BOOL(WINAPI*)(HANDLE);
    using DxRegisterObjectFunction = HANDLE(WINAPI*)(HANDLE, void*, GLuint, GLenum, GLenum);
    using DxUnregisterObjectFunction = BOOL(WINAPI*)(HANDLE, HANDLE);
    using DxLockObjectsFunction = BOOL(WINAPI*)(HANDLE, GLint, HANDLE*);

    // The process's Direct3D device and OpenGL's hold on it, made the first
    // time anything shares and kept for the process's life.
    struct Interop
    {
        bool isTried = false;
        bool isAvailable = false;
        std::string reason;
        ID3D11Device* device = nullptr;
        ID3D11DeviceContext* deviceContext = nullptr;
        HANDLE interopDevice = nullptr;
        DxOpenDeviceFunction openDevice = nullptr;
        DxCloseDeviceFunction closeDevice = nullptr;
        DxRegisterObjectFunction registerObject = nullptr;
        DxUnregisterObjectFunction unregisterObject = nullptr;
        DxLockObjectsFunction lockObjects = nullptr;
        DxLockObjectsFunction unlockObjects = nullptr;
    };
    Interop g_interop;

    template <typename FunctionType>
    void LoadFunction(FunctionType& function, const char* name)
    {
        function = reinterpret_cast<FunctionType>(glfwGetProcAddress(name));
    }

    // The scissor test off for a copy between framebuffers, which it would
    // clip, and back as it was when this goes.
    struct ScissorOff
    {
        GLboolean wasEnabled = GL_FALSE;

        ScissorOff()
        {
            wasEnabled = glIsEnabled(GL_SCISSOR_TEST);
            glDisable(GL_SCISSOR_TEST);
        }

        ~ScissorOff()
        {
            if (wasEnabled == GL_TRUE)
            {
                glEnable(GL_SCISSOR_TEST);
            }
        }
    };

    // The framebuffers bound, put back when this goes.
    struct BoundFramebuffers
    {
        GLint drawFramebuffer = 0;
        GLint readFramebuffer = 0;

        BoundFramebuffers()
        {
            glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING, &drawFramebuffer);
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
        }

        ~BoundFramebuffers()
        {
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, static_cast<GLuint>(drawFramebuffer));
            glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        }
    };

    // One texture of the size given, made shared, and OpenGL's name for it
    // attached to a framebuffer. False with why.
    bool MakeSharedTexture(Interop& interop, int width, int height, ID3D11Texture2D** outTexture, HANDLE* outSharedHandle,
                           HANDLE* outInteropObject, GLuint* outGlTexture, GLuint* outFramebuffer, std::string& outError)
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
        if (FAILED(interop.device->CreateTexture2D(&description, nullptr, outTexture)))
        {
            outError = "Direct3D could not make a " + std::to_string(width) + " x " + std::to_string(height) + " texture";
            return false;
        }
        IDXGIResource* resource = nullptr;
        if (FAILED((*outTexture)->QueryInterface(__uuidof(IDXGIResource), reinterpret_cast<void**>(&resource))))
        {
            outError = "the texture has no shared handle";
            return false;
        }
        HRESULT handleResult = resource->GetSharedHandle(outSharedHandle);
        resource->Release();
        if (FAILED(handleResult) || *outSharedHandle == nullptr)
        {
            outError = "the texture has no shared handle";
            return false;
        }
        glGenTextures(1, outGlTexture);
        *outInteropObject =
            interop.registerObject(interop.interopDevice, *outTexture, *outGlTexture, GL_TEXTURE_2D, kAccessReadWrite);
        if (*outInteropObject == nullptr)
        {
            outError = "OpenGL could not take the texture (wglDXRegisterObjectNV, error " +
                       std::to_string(GetLastError()) + ")";
            return false;
        }
        BoundFramebuffers bound;
        glGenFramebuffers(1, outFramebuffer);
        interop.lockObjects(interop.interopDevice, 1, outInteropObject);
        glBindFramebuffer(GL_FRAMEBUFFER, *outFramebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, *outGlTexture, 0);
        GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
        interop.unlockObjects(interop.interopDevice, 1, outInteropObject);
        if (status != GL_FRAMEBUFFER_COMPLETE)
        {
            outError = "the shared texture cannot be drawn into";
            return false;
        }
        return true;
    }

    Interop& EnsureInterop()
    {
        Interop& interop = g_interop;
        if (interop.isTried)
        {
            return interop;
        }
        interop.isTried = true;
        if (glfwExtensionSupported("WGL_NV_DX_interop2") != GLFW_TRUE)
        {
            interop.reason = "this graphics driver does not offer WGL_NV_DX_interop2";
            return interop;
        }
        LoadFunction(interop.openDevice, "wglDXOpenDeviceNV");
        LoadFunction(interop.closeDevice, "wglDXCloseDeviceNV");
        LoadFunction(interop.registerObject, "wglDXRegisterObjectNV");
        LoadFunction(interop.unregisterObject, "wglDXUnregisterObjectNV");
        LoadFunction(interop.lockObjects, "wglDXLockObjectsNV");
        LoadFunction(interop.unlockObjects, "wglDXUnlockObjectsNV");
        if (interop.openDevice == nullptr || interop.registerObject == nullptr || interop.unregisterObject == nullptr ||
            interop.lockObjects == nullptr || interop.unlockObjects == nullptr)
        {
            interop.reason = "WGL_NV_DX_interop2 is offered without its functions";
            return interop;
        }
        D3D_FEATURE_LEVEL level = D3D_FEATURE_LEVEL_11_0;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
                                     0, D3D11_SDK_VERSION, &interop.device, &level, &interop.deviceContext)))
        {
            interop.reason = "Direct3D 11 could not make a device";
            return interop;
        }
        interop.interopDevice = interop.openDevice(interop.device);
        if (interop.interopDevice == nullptr)
        {
            interop.reason = "OpenGL could not open the Direct3D device (wglDXOpenDeviceNV, error " +
                             std::to_string(GetLastError()) + "): the two may be on different graphics cards";
            return interop;
        }
        // Tried for real, as Spout does: a texture made, taken and let go.
        ID3D11Texture2D* texture = nullptr;
        HANDLE sharedHandle = nullptr;
        HANDLE interopObject = nullptr;
        GLuint glTexture = 0;
        GLuint framebuffer = 0;
        std::string error;
        bool isMade = MakeSharedTexture(interop, 64, 64, &texture, &sharedHandle, &interopObject, &glTexture, &framebuffer,
                                        error);
        if (framebuffer != 0)
        {
            glDeleteFramebuffers(1, &framebuffer);
        }
        if (interopObject != nullptr)
        {
            interop.unregisterObject(interop.interopDevice, interopObject);
        }
        if (glTexture != 0)
        {
            glDeleteTextures(1, &glTexture);
        }
        if (texture != nullptr)
        {
            texture->Release();
        }
        if (!isMade)
        {
            interop.reason = error;
            return interop;
        }
        interop.isAvailable = true;
        LogService::Log("[SharedSurface] Textures are shared between processes through WGL_NV_DX_interop2.");
        return interop;
    }
}

namespace SharedSurface
{
    bool IsAvailable(std::string& outReason)
    {
        Interop& interop = EnsureInterop();
        outReason = interop.reason;
        return interop.isAvailable;
    }

    Producer::~Producer()
    {
        Release();
    }

    void Producer::Release()
    {
        Interop& interop = g_interop;
        for (Texture& held : textures)
        {
            if (held.framebuffer != 0)
            {
                glDeleteFramebuffers(1, &held.framebuffer);
            }
            if (held.interopObject != nullptr && interop.interopDevice != nullptr)
            {
                interop.unregisterObject(interop.interopDevice, static_cast<HANDLE>(held.interopObject));
            }
            if (held.glTexture != 0)
            {
                glDeleteTextures(1, &held.glTexture);
            }
            if (held.texture != nullptr)
            {
                static_cast<ID3D11Texture2D*>(held.texture)->Release();
            }
            held = Texture();
        }
        width = 0;
        height = 0;
        latest = -1;
    }

    bool Producer::Resize(int newWidth, int newHeight, std::string& outError)
    {
        Interop& interop = EnsureInterop();
        if (!interop.isAvailable)
        {
            outError = interop.reason;
            return false;
        }
        Release();
        for (Texture& made : textures)
        {
            ID3D11Texture2D* texture = nullptr;
            HANDLE sharedHandle = nullptr;
            HANDLE interopObject = nullptr;
            bool isMade = MakeSharedTexture(interop, newWidth, newHeight, &texture, &sharedHandle, &interopObject,
                                            &made.glTexture, &made.framebuffer, outError);
            made.texture = texture;
            made.sharedHandle = sharedHandle;
            made.interopObject = interopObject;
            if (!isMade)
            {
                Release();
                return false;
            }
        }
        width = newWidth;
        height = newHeight;
        generation++;
        latest = -1;
        return true;
    }

    int Producer::Publish(unsigned int sourceFramebuffer)
    {
        Interop& interop = g_interop;
        if (width <= 0 || height <= 0 || !interop.isAvailable)
        {
            return -1;
        }
        int next = (latest + 1) % kTextureCount;
        HANDLE interopObject = static_cast<HANDLE>(textures[next].interopObject);
        {
            BoundFramebuffers bound;
            ScissorOff scissorOff;
            interop.lockObjects(interop.interopDevice, 1, &interopObject);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, sourceFramebuffer);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, textures[next].framebuffer);
            glBlitFramebuffer(0, 0, width, height, 0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
            glBindFramebuffer(GL_DRAW_FRAMEBUFFER, 0);
            interop.unlockObjects(interop.interopDevice, 1, &interopObject);
        }
        // Handed to the GPU before the shell is told the frame is there.
        interop.deviceContext->Flush();
        latest = next;
        return latest;
    }

    long long Producer::Handle(int index) const
    {
        if (index < 0 || index >= kTextureCount)
        {
            return 0;
        }
        return static_cast<long long>(reinterpret_cast<intptr_t>(textures[index].sharedHandle));
    }

    Consumer::~Consumer()
    {
        Release();
    }

    void Consumer::Release()
    {
        Interop& interop = g_interop;
        for (Texture& held : textures)
        {
            if (held.framebuffer != 0)
            {
                glDeleteFramebuffers(1, &held.framebuffer);
            }
            if (held.interopObject != nullptr && interop.interopDevice != nullptr)
            {
                interop.unregisterObject(interop.interopDevice, static_cast<HANDLE>(held.interopObject));
            }
            if (held.glTexture != 0)
            {
                glDeleteTextures(1, &held.glTexture);
            }
            if (held.texture != nullptr)
            {
                static_cast<ID3D11Texture2D*>(held.texture)->Release();
            }
            held = Texture();
        }
        width = 0;
        height = 0;
        isOpen = false;
    }

    bool Consumer::Open(const long long handles[kTextureCount], int chainWidth, int chainHeight)
    {
        Interop& interop = EnsureInterop();
        if (!interop.isAvailable)
        {
            return false;
        }
        Texture opened[kTextureCount];
        bool isAllOpen = true;
        BoundFramebuffers bound;
        for (int index = 0; index < kTextureCount && isAllOpen; index++)
        {
            ID3D11Texture2D* texture = nullptr;
            HANDLE sharedHandle = reinterpret_cast<HANDLE>(static_cast<intptr_t>(handles[index]));
            if (sharedHandle == nullptr ||
                FAILED(interop.device->OpenSharedResource(sharedHandle, __uuidof(ID3D11Texture2D),
                                                          reinterpret_cast<void**>(&texture))))
            {
                isAllOpen = false;
                break;
            }
            opened[index].texture = texture;
            glGenTextures(1, &opened[index].glTexture);
            HANDLE interopObject = interop.registerObject(interop.interopDevice, texture, opened[index].glTexture,
                                                          GL_TEXTURE_2D, kAccessReadOnly);
            opened[index].interopObject = interopObject;
            if (interopObject == nullptr)
            {
                isAllOpen = false;
                break;
            }
            glGenFramebuffers(1, &opened[index].framebuffer);
            interop.lockObjects(interop.interopDevice, 1, &interopObject);
            glBindFramebuffer(GL_READ_FRAMEBUFFER, opened[index].framebuffer);
            glFramebufferTexture2D(GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, opened[index].glTexture, 0);
            isAllOpen = glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
            interop.unlockObjects(interop.interopDevice, 1, &interopObject);
        }
        if (!isAllOpen)
        {
            for (Texture& failed : opened)
            {
                if (failed.framebuffer != 0)
                {
                    glDeleteFramebuffers(1, &failed.framebuffer);
                }
                if (failed.interopObject != nullptr)
                {
                    interop.unregisterObject(interop.interopDevice, static_cast<HANDLE>(failed.interopObject));
                }
                if (failed.glTexture != 0)
                {
                    glDeleteTextures(1, &failed.glTexture);
                }
                if (failed.texture != nullptr)
                {
                    static_cast<ID3D11Texture2D*>(failed.texture)->Release();
                }
            }
            return false;
        }
        Release();
        for (int index = 0; index < kTextureCount; index++)
        {
            textures[index] = opened[index];
        }
        width = chainWidth;
        height = chainHeight;
        isOpen = true;
        return true;
    }

    void Consumer::Draw(int index, int sourceX, int sourceY, int drawWidth, int drawHeight, int targetX,
                        int targetY) const
    {
        Interop& interop = g_interop;
        if (!isOpen || index < 0 || index >= kTextureCount || !interop.isAvailable || drawWidth <= 0 ||
            drawHeight <= 0)
        {
            return;
        }
        HANDLE interopObject = static_cast<HANDLE>(textures[index].interopObject);
        GLint readFramebuffer = 0;
        glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &readFramebuffer);
        ScissorOff scissorOff;
        interop.lockObjects(interop.interopDevice, 1, &interopObject);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, textures[index].framebuffer);
        glBlitFramebuffer(sourceX, sourceY, sourceX + drawWidth, sourceY + drawHeight, targetX, targetY,
                          targetX + drawWidth, targetY + drawHeight, GL_COLOR_BUFFER_BIT, GL_NEAREST);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, static_cast<GLuint>(readFramebuffer));
        interop.unlockObjects(interop.interopDevice, 1, &interopObject);
    }
}
#else
namespace SharedSurface
{
    bool IsAvailable(std::string& outReason)
    {
        outReason = "sharing a tab's picture with a shell's window is not built for this platform yet "
                    "(editor-tabs-shell.md M8)";
        return false;
    }

    Producer::~Producer() = default;

    void Producer::Release()
    {
    }

    bool Producer::Resize(int, int, std::string& outError)
    {
        IsAvailable(outError);
        return false;
    }

    int Producer::Publish(unsigned int)
    {
        return -1;
    }

    long long Producer::Handle(int) const
    {
        return 0;
    }

    Consumer::~Consumer() = default;

    void Consumer::Release()
    {
    }

    bool Consumer::Open(const long long[kTextureCount], int, int)
    {
        return false;
    }

    void Consumer::Draw(int, int, int, int, int, int, int) const
    {
    }
}
#endif
