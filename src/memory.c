
#include <windows.h>
#include "memory.h"

MemoryInfo memory_get_info(void)
{
    MEMORYSTATUSEX status = {0};
    MemoryInfo info = {0};

    status.dwLength = sizeof(MEMORYSTATUSEX);

    if (!GlobalMemoryStatusEx(&status))
    {
        return info;
    }

    ULONGLONG total = status.ullTotalPhys;
    ULONGLONG available = status.ullAvailPhys;

    ULONGLONG used = total - available;

    info.total_mb =
        total / (1024ULL * 1024ULL);

    info.used_mb =
        used / (1024ULL * 1024ULL);

    info.usage_percent =
        (double)status.dwMemoryLoad;

    return info;
}
