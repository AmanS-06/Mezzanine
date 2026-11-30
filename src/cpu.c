
#include <windows.h>
#include "cpu.h"

typedef BOOL (WINAPI *GetSystemTimesFn)(
    LPFILETIME,
    LPFILETIME,
    LPFILETIME
);

static ULONGLONG previous_idle = 0;
static ULONGLONG previous_kernel = 0;
static ULONGLONG previous_user = 0;

static BOOL initialized = FALSE;
static GetSystemTimesFn get_system_times = NULL;

static ULONGLONG filetime_to_u64(FILETIME ft)
{
    ULARGE_INTEGER value;

    value.LowPart = ft.dwLowDateTime;
    value.HighPart = ft.dwHighDateTime;

    return value.QuadPart;
}

double cpu_get_usage(void)
{
    FILETIME idle_time;
    FILETIME kernel_time;
    FILETIME user_time;

    // Load GetSystemTimes dynamically.
    if (!get_system_times)
    {
        HMODULE kernel = GetModuleHandleW(L"kernel32.dll");

        if (!kernel)
            return 0.0;

        get_system_times = (GetSystemTimesFn)
            GetProcAddress(kernel, "GetSystemTimes");

        if (!get_system_times)
            return 0.0;
    }

    if (!get_system_times(
        &idle_time,
        &kernel_time,
        &user_time))
    {
        return 0.0;
    }

    ULONGLONG idle = filetime_to_u64(idle_time);
    ULONGLONG kernel = filetime_to_u64(kernel_time);
    ULONGLONG user = filetime_to_u64(user_time);

    if (!initialized)
    {
        previous_idle = idle;
        previous_kernel = kernel;
        previous_user = user;

        initialized = TRUE;

        return 0.0;
    }

    ULONGLONG idle_delta = idle - previous_idle;
    ULONGLONG kernel_delta = kernel - previous_kernel;
    ULONGLONG user_delta = user - previous_user;

    ULONGLONG total_delta = kernel_delta + user_delta;

    previous_idle = idle;
    previous_kernel = kernel;
    previous_user = user;

    if (total_delta == 0 || idle_delta > total_delta)
        return 0.0;

    double usage =
        100.0 * (double)(total_delta - idle_delta)
        / (double)total_delta;

    if (usage < 0.0) usage = 0.0;
    if (usage > 100.0) usage = 100.0;

    return usage;
}
