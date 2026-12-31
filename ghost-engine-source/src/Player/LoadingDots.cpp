#include "LoadingDots.h"

#ifdef _WIN32

#include "Contexts/Services/LogService.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <d3d11.h>
#include <dcomp.h>
#include <dxgi.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;

struct LoadingDots::Parts
{
    // The processor's own Direct3D (WARP): it draws one dot once, and a
    // graphics card's would be a second driver to wake for it.
    ComPtr<ID3D11Device> drawingDevice;
    ComPtr<ID3D11DeviceContext> drawingContext;
    ComPtr<IDCompositionDevice> compositor;
    ComPtr<IDCompositionTarget> target;
    ComPtr<IDCompositionVisual> all;
    std::array<ComPtr<IDCompositionVisual>, Count> dots;
    glm::vec3 ink = glm::vec3(1.0f);
    Layout layout;

    bool Make(HWND window)
    {
        ComPtr<IDXGIDevice> drawingDeviceAsDxgi;
        return Took(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT,
                                      nullptr, 0, D3D11_SDK_VERSION, &drawingDevice, nullptr, &drawingContext),
                    "D3D11CreateDevice") &&
               Took(drawingDevice.As(&drawingDeviceAsDxgi), "IDXGIDevice") &&
               Took(DCompositionCreateDevice(drawingDeviceAsDxgi.Get(), IID_PPV_ARGS(&compositor)),
                    "DCompositionCreateDevice") &&
               Took(compositor->CreateTargetForHwnd(window, TRUE, &target), "CreateTargetForHwnd") &&
               Took(compositor->CreateVisual(&all), "CreateVisual") && MakeAppear() && MakeTurn() &&
               Took(target->SetRoot(all.Get()), "SetRoot");
    }

    // All of them together: nothing, then come in, then there.
    bool MakeAppear()
    {
        ComPtr<IDCompositionAnimation> appear;
        ComPtr<IDCompositionEffectGroup> effect;
        return Took(compositor->CreateAnimation(&appear), "CreateAnimation") &&
               Took(appear->AddCubic(0.0, 0.0f, 0.0f, 0.0f, 0.0f), "AddCubic") &&
               Took(appear->AddCubic(AppearAfterSeconds, 0.0f, 1.0f / AppearSeconds, 0.0f, 0.0f), "AddCubic") &&
               Took(appear->End(AppearAfterSeconds + AppearSeconds, 1.0f), "End") &&
               Took(compositor->CreateEffectGroup(&effect), "CreateEffectGroup") &&
               Took(effect->SetOpacity(appear.Get()), "SetOpacity") && Took(all->SetEffect(effect.Get()), "SetEffect");
    }

    bool MakeTurn()
    {
        for (int index = 0; index < Count; index++)
        {
            ComPtr<IDCompositionVisual>& dot = dots[static_cast<size_t>(index)];
            ComPtr<IDCompositionAnimation> turn;
            ComPtr<IDCompositionEffectGroup> effect;
            const float phaseDegrees = -360.0f * TurnBetweenDots * static_cast<float>(index);
            const bool isMade =
                Took(compositor->CreateVisual(&dot), "CreateVisual") &&
                Took(compositor->CreateAnimation(&turn), "CreateAnimation") &&
                Took(turn->AddSinusoidal(0.0, FaintestShare + TurningShare / 2.0f, TurningShare / 2.0f, TurnsPerSecond,
                                         phaseDegrees),
                     "AddSinusoidal") &&
                Took(compositor->CreateEffectGroup(&effect), "CreateEffectGroup") &&
                Took(effect->SetOpacity(turn.Get()), "SetOpacity") && Took(dot->SetEffect(effect.Get()), "SetEffect") &&
                Took(all->AddVisual(dot.Get(), FALSE, nullptr), "AddVisual");
            if (!isMade)
            {
                return false;
            }
        }
        return true;
    }

    // One dot's picture, its edge a pixel soft, given to all three where they
    // stand.
    bool Lay(const Layout& wanted)
    {
        const int side = std::max(2 * static_cast<int>(std::ceil(wanted.radius)) + 2, 4);
        const float middle = static_cast<float>(side) / 2.0f;
        std::vector<std::uint32_t> pixels(static_cast<size_t>(side) * static_cast<size_t>(side));
        for (int row = 0; row < side; row++)
        {
            for (int column = 0; column < side; column++)
            {
                const float distance = std::hypot(static_cast<float>(column) + 0.5f - middle,
                                                  static_cast<float>(row) + 0.5f - middle);
                const float cover = std::clamp(wanted.radius + 0.5f - distance, 0.0f, 1.0f);
                pixels[static_cast<size_t>(row * side + column)] = Premultiplied(cover);
            }
        }

        ComPtr<IDCompositionSurface> surface;
        ComPtr<ID3D11Texture2D> texture;
        POINT corner = {};
        const UINT sideAsUnsigned = static_cast<UINT>(side);
        if (!Took(compositor->CreateSurface(sideAsUnsigned, sideAsUnsigned, DXGI_FORMAT_B8G8R8A8_UNORM,
                                            DXGI_ALPHA_MODE_PREMULTIPLIED, &surface),
                  "CreateSurface") ||
            !Took(surface->BeginDraw(nullptr, IID_PPV_ARGS(&texture), &corner), "BeginDraw"))
        {
            return false;
        }
        const UINT left = static_cast<UINT>(corner.x);
        const UINT top = static_cast<UINT>(corner.y);
        const D3D11_BOX box = {left, top, 0, left + sideAsUnsigned, top + sideAsUnsigned, 1};
        drawingContext->UpdateSubresource(texture.Get(), 0, &box, pixels.data(), sideAsUnsigned * 4, 0);
        if (!Took(surface->EndDraw(), "EndDraw"))
        {
            return false;
        }

        for (int index = 0; index < Count; index++)
        {
            IDCompositionVisual* dot = dots[static_cast<size_t>(index)].Get();
            const float fromMiddle = static_cast<float>(index - Count / 2) * wanted.spacing;
            if (!Took(dot->SetContent(surface.Get()), "SetContent") ||
                !Took(dot->SetOffsetX(std::round(wanted.middle.x + fromMiddle - middle)), "SetOffsetX") ||
                !Took(dot->SetOffsetY(std::round(wanted.middle.y - middle)), "SetOffsetY"))
            {
                return false;
            }
        }
        layout = wanted;
        return Took(compositor->Commit(), "Commit");
    }

    std::uint32_t Premultiplied(float cover) const
    {
        auto byteOf = [](float share)
        {
            return static_cast<std::uint32_t>(std::lround(std::clamp(share, 0.0f, 1.0f) * 255.0f));
        };
        return (byteOf(cover) << 24) | (byteOf(ink.r * cover) << 16) | (byteOf(ink.g * cover) << 8) |
               byteOf(ink.b * cover);
    }

    static bool Took(HRESULT result, const char* step)
    {
        if (SUCCEEDED(result))
        {
            return true;
        }
        char code[16] = {};
        std::snprintf(code, sizeof(code), "%08lx", static_cast<unsigned long>(result));
        LogService::Log(std::string("[Player] The system does not turn the splash's dots (") + step + ", " + code +
                        "): the player draws them.");
        return false;
    }
};

LoadingDots::LoadingDots() = default;

LoadingDots::~LoadingDots()
{
    if (parts != nullptr)
    {
        parts->target->SetRoot(nullptr);
        parts->compositor->Commit();
    }
}

bool LoadingDots::Show(void* systemWindow, const glm::vec3& ink, const Layout& layout)
{
    if (systemWindow == nullptr || parts != nullptr)
    {
        return parts != nullptr;
    }
    std::unique_ptr<Parts> made = std::make_unique<Parts>();
    made->ink = ink;
    if (!made->Make(static_cast<HWND>(systemWindow)) || !made->Lay(layout))
    {
        return false;
    }
    parts = std::move(made);
    return true;
}

bool LoadingDots::IsShown() const
{
    return parts != nullptr;
}

void LoadingDots::Place(const Layout& layout)
{
    if (parts != nullptr && !(parts->layout == layout))
    {
        parts->Lay(layout);
    }
}

#else

struct LoadingDots::Parts
{
};

LoadingDots::LoadingDots() = default;
LoadingDots::~LoadingDots() = default;

bool LoadingDots::Show(void*, const glm::vec3&, const Layout&)
{
    return false;
}

bool LoadingDots::IsShown() const
{
    return false;
}

void LoadingDots::Place(const Layout&)
{
}

#endif
