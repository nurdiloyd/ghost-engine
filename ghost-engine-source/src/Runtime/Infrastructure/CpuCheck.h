#pragma once

// Whether this processor can run the engine at all (jolt-physics.md D3).
//
// The runtime is built for AVX2 and FMA, as Jolt Physics is shipped and
// measured, and with them the F16C, LZCNT and BMI1 instructions Jolt uses
// beside them: every Intel processor since 2013 and AMD since 2015 has them.
// On one that has not, the first such instruction ends the process with
// nothing said. So an executable asks first, at the top of its main, and says
// so in a box.
//
// HEADER ONLY, and included by the executables' own sources alone: those are
// not compiled for AVX2, where anything in the runtime's library is. What
// this cannot cover is the library's own static initialisers, which the
// loader runs before main: a processor that stops there stops unannounced, as
// before.
//
// Windows on x64 only (D12); everywhere else it answers yes.

#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
#include <cstdlib>
#include <intrin.h>
#include <windows.h>
#endif

namespace CpuCheck
{
#if defined(_WIN32) && (defined(_M_X64) || defined(__x86_64__))
    inline bool HasWhatTheRuntimeNeeds()
    {
        // GHOST_PRETEND_OLD_CPU: the refusal, on a machine that has them all,
        // which is every machine this is developed on.
        char* pretended = nullptr;
        std::size_t pretendedLength = 0;
        if (_dupenv_s(&pretended, &pretendedLength, "GHOST_PRETEND_OLD_CPU") == 0 && pretended != nullptr)
        {
            std::free(pretended);
            return false;
        }

        int registers[4] = {0, 0, 0, 0};
        __cpuid(registers, 0);
        int highestLeaf = registers[0];
        if (highestLeaf < 7)
        {
            return false;
        }

        __cpuid(registers, 1);
        bool hasFma = (registers[2] & (1 << 12)) != 0;
        bool hasOsSave = (registers[2] & (1 << 27)) != 0;
        bool hasAvx = (registers[2] & (1 << 28)) != 0;
        bool hasF16c = (registers[2] & (1 << 29)) != 0;
        if (!hasFma || !hasOsSave || !hasAvx || !hasF16c)
        {
            return false;
        }

        // The system must keep the wide registers across a thread switch too.
        unsigned long long savedState = _xgetbv(0);
        if ((savedState & 0x6) != 0x6)
        {
            return false;
        }

        __cpuidex(registers, 7, 0);
        bool hasBmi1 = (registers[1] & (1 << 3)) != 0;
        bool hasAvx2 = (registers[1] & (1 << 5)) != 0;

        __cpuid(registers, static_cast<int>(0x80000001u));
        bool hasLzcnt = (registers[2] & (1 << 5)) != 0;

        return hasAvx2 && hasBmi1 && hasLzcnt;
    }

    // False, with a box saying why, when the processor cannot run the
    // runtime: the caller returns from main at once.
    inline bool AllowsStart(const wchar_t* title)
    {
        if (HasWhatTheRuntimeNeeds())
        {
            return true;
        }
        MessageBoxW(nullptr,
                    L"This computer's processor is too old to run this program.\n\n"
                    L"It needs AVX2 and FMA, which Intel processors have had since 2013 and AMD processors "
                    L"since 2015.",
                    title, MB_OK | MB_ICONERROR);
        return false;
    }
#else
    inline bool AllowsStart(const wchar_t*)
    {
        return true;
    }
#endif
}
