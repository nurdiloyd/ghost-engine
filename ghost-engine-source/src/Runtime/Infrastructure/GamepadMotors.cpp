#include "Infrastructure/GamepadMotors.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <xinput.h>
#endif

#include <algorithm>
#include <chrono>
#include <cmath>

namespace
{
#ifdef _WIN32
    using GetStateFunction = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
    using SetStateFunction = DWORD(WINAPI*)(DWORD, XINPUT_VIBRATION*);

    struct XInputLibrary
    {
        GetStateFunction getState = nullptr;
        SetStateFunction setState = nullptr;
    };

    // Loaded as GLFW loads its own, and never linked: a Windows without it
    // still starts the game.
    const XInputLibrary& TheLibrary()
    {
        static const XInputLibrary s_library = []()
        {
            XInputLibrary library;
            HMODULE module = LoadLibraryExW(L"xinput1_4.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
            if (module != nullptr)
            {
                library.getState = reinterpret_cast<GetStateFunction>(GetProcAddress(module, "XInputGetState"));
                library.setState = reinterpret_cast<SetStateFunction>(GetProcAddress(module, "XInputSetState"));
            }
            return library;
        }();
        return s_library;
    }

    // The first pad there is, as the bridge reads the first: asked again when
    // it stops answering, and not more than once in two seconds, since asking
    // after a pad that is not there is slow.
    int FirstPad()
    {
        static int s_pad = -1;
        static std::chrono::steady_clock::time_point s_askedAt;
        XINPUT_STATE state = {};
        if (s_pad >= 0 && TheLibrary().getState(static_cast<DWORD>(s_pad), &state) == ERROR_SUCCESS)
        {
            return s_pad;
        }
        s_pad = -1;
        const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
        if (now - s_askedAt < std::chrono::seconds(2))
        {
            return -1;
        }
        s_askedAt = now;
        for (DWORD pad = 0; pad < XUSER_MAX_COUNT && s_pad < 0; ++pad)
        {
            if (TheLibrary().getState(pad, &state) == ERROR_SUCCESS)
            {
                s_pad = static_cast<int>(pad);
            }
        }
        return s_pad;
    }
#endif
}

void GamepadMotors::Turn(float low, float high)
{
#ifdef _WIN32
    // In sixty-four steps: finer is not felt, and each is a message to the pad.
    constexpr float kSteps = 64.0f;
    static int s_low = 0;
    static int s_high = 0;
    const int lowStep = static_cast<int>(std::lround(std::clamp(low, 0.0f, 1.0f) * kSteps));
    const int highStep = static_cast<int>(std::lround(std::clamp(high, 0.0f, 1.0f) * kSteps));
    if ((lowStep == s_low && highStep == s_high) || TheLibrary().setState == nullptr || TheLibrary().getState == nullptr)
    {
        return;
    }
    const int pad = FirstPad();
    if (pad < 0)
    {
        return;
    }
    XINPUT_VIBRATION vibration = {};
    vibration.wLeftMotorSpeed = static_cast<WORD>(static_cast<float>(lowStep) / kSteps * 65535.0f);
    vibration.wRightMotorSpeed = static_cast<WORD>(static_cast<float>(highStep) / kSteps * 65535.0f);
    if (TheLibrary().setState(static_cast<DWORD>(pad), &vibration) == ERROR_SUCCESS)
    {
        s_low = lowStep;
        s_high = highStep;
    }
#else
    (void)low;
    (void)high;
#endif
}
