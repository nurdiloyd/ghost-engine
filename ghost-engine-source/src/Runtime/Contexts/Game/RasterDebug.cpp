#include "Contexts/Game/RasterDebug.h"

#include <chrono>

RasterDebugSettings& RasterDebug()
{
    static RasterDebugSettings settings;
    return settings;
}

RasterObjectCounts& LastRasterObjects()
{
    static RasterObjectCounts counts;
    return counts;
}

RasterWorkTotals& RasterWork()
{
    static RasterWorkTotals totals;
    return totals;
}

namespace
{
    long long RasterWorkNowMicroseconds()
    {
        return std::chrono::duration_cast<std::chrono::microseconds>(
                   std::chrono::steady_clock::now().time_since_epoch())
            .count();
    }
}

RasterWorkTimer::RasterWorkTimer(long long& sum) : sum(sum), startMicroseconds(RasterWorkNowMicroseconds())
{
}

RasterWorkTimer::~RasterWorkTimer()
{
    sum += RasterWorkNowMicroseconds() - startMicroseconds;
}
