#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "gpu.h"

/*
 * HOW GPU STATS ARE READ
 *
 * NVIDIA's driver ships nvidia-smi.exe, a command-line tool that prints
 * GPU stats. We start it ONCE, hidden, in "repeat" mode:
 *
 *   nvidia-smi --query-gpu=utilization.gpu,temperature.gpu,memory.used,
 *              memory.total --format=csv,noheader,nounits -lms 2000
 *
 * It then prints a line like "20, 58, 1027, 8188" every 2 seconds. A
 * background thread reads those lines and keeps the latest values.
 *
 * (Why not NVIDIA's library, nvml.dll, directly? It only exists as 64-bit,
 * and this HUD is built as a 32-bit program by the MinGW compiler.)
 *
 * The process is put in a "job object" that kills it automatically when
 * the HUD exits, even if the HUD crashes, so it never stays behind.
 */

#define INTERVAL_MS   2000
#define STALE_MS      10000     /* no line for this long = no data */
#define RETRY_MS      30000     /* if it stops, try starting again after this */

static CRITICAL_SECTION lock;
static BOOL lock_ready = FALSE;

static HANDLE job = NULL;
static HANDLE process = NULL;
static HANDLE reader = NULL;
static HANDLE pipe_read = NULL;

static GpuInfo latest;          /* protected by `lock` */
static DWORD latest_time = 0;
static DWORD last_start_attempt = 0;
static BOOL never_works = FALSE;  /* no nvidia-smi on this PC: stop trying */

/* Path to nvidia-smi.exe, or FALSE if it isn't installed. */
static BOOL find_nvidia_smi(wchar_t *path, DWORD size)
{
    wchar_t windows[MAX_PATH];
    if (!GetWindowsDirectoryW(windows, MAX_PATH)) {
        return FALSE;
    }

    /*
     * A 32-bit program asking for "System32" is silently sent to
     * "SysWOW64" by Windows. "Sysnative" is the way to reach the real
     * System32 from a 32-bit program.
     */
    const wchar_t *candidates[3] = {
        L"%ls\\Sysnative\\nvidia-smi.exe",
        L"%ls\\System32\\nvidia-smi.exe",
        NULL,
    };
    for (int i = 0; candidates[i]; i++) {
        _snwprintf(path, size - 1, candidates[i], windows);
        path[size - 1] = L'\0';
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) {
            return TRUE;
        }
    }

    wcsncpy(path, L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvidia-smi.exe", size - 1);
    path[size - 1] = L'\0';
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

/* Parse "20, 58, 1027, 8188" (usage %, temp °C, used MiB, total MiB). */
static void handle_line(const char *line)
{
    double usage, temp, used, total;
    if (sscanf(line, " %lf , %lf , %lf , %lf", &usage, &temp, &used, &total) != 4) {
        return;   /* e.g. "[N/A]" while the GPU is starting up */
    }

    EnterCriticalSection(&lock);
    latest.available = TRUE;
    latest.usage_percent = usage;
    latest.temperature_c = (int)(temp + 0.5);
    latest.vram_used_mb = used;
    latest.vram_total_mb = total;
    latest_time = GetTickCount();
    LeaveCriticalSection(&lock);
}

static DWORD WINAPI reader_thread(LPVOID pipe)
{
    char buffer[512];
    int length = 0;

    for (;;) {
        DWORD got = 0;
        if (!ReadFile((HANDLE)pipe, buffer + length,
                      (DWORD)(sizeof(buffer) - 1 - length), &got, NULL) || got == 0) {
            break;      /* nvidia-smi exited (or we stopped it) */
        }
        length += (int)got;
        buffer[length] = '\0';

        /* Handle every complete line; keep a partial one for next time. */
        char *start = buffer;
        char *newline;
        while ((newline = strchr(start, '\n')) != NULL) {
            *newline = '\0';
            handle_line(start);
            start = newline + 1;
        }
        length = (int)strlen(start);
        memmove(buffer, start, (size_t)length + 1);

        if (length >= (int)sizeof(buffer) - 1) {
            length = 0;  /* absurdly long line: drop it */
        }
    }
    return 0;
}

static void stop_reader(void)
{
    if (job) {
        TerminateJobObject(job, 0);     /* ends nvidia-smi -> pipe closes */
    }
    if (reader) {
        WaitForSingleObject(reader, 2000);
        CloseHandle(reader);
        reader = NULL;
    }
    if (pipe_read) { CloseHandle(pipe_read); pipe_read = NULL; }
    if (process)   { CloseHandle(process);   process = NULL; }
    if (job)       { CloseHandle(job);       job = NULL; }
}

static BOOL start_reader(void)
{
    wchar_t exe[MAX_PATH];
    if (!find_nvidia_smi(exe, MAX_PATH)) {
        never_works = TRUE;             /* no NVIDIA driver here */
        return FALSE;
    }

    /* Job object: kill nvidia-smi when the HUD goes away. */
    job = CreateJobObjectW(NULL, NULL);
    if (!job) return FALSE;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits;
    ZeroMemory(&limits, sizeof(limits));
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation,
                            &limits, sizeof(limits));

    /* A pipe to read nvidia-smi's output. */
    SECURITY_ATTRIBUTES sa = { sizeof(sa), NULL, TRUE };
    HANDLE pipe_write = NULL;
    if (!CreatePipe(&pipe_read, &pipe_write, &sa, 0)) {
        stop_reader();
        return FALSE;
    }
    SetHandleInformation(pipe_read, HANDLE_FLAG_INHERIT, 0);  /* ours only */

    wchar_t command[MAX_PATH + 200];
    _snwprintf(command, MAX_PATH + 199,
               L"\"%ls\" --query-gpu=utilization.gpu,temperature.gpu,"
               L"memory.used,memory.total --format=csv,noheader,nounits -lms %d",
               exe, INTERVAL_MS);
    command[MAX_PATH + 199] = L'\0';

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = pipe_write;
    si.hStdError = pipe_write;
    si.hStdInput = NULL;

    PROCESS_INFORMATION pi;
    BOOL ok = CreateProcessW(NULL, command, NULL, NULL, TRUE,
                             CREATE_NO_WINDOW | CREATE_SUSPENDED,
                             NULL, NULL, &si, &pi);
    CloseHandle(pipe_write);   /* the child has its own copy now */

    if (!ok) {
        stop_reader();
        return FALSE;
    }

    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    process = pi.hProcess;

    reader = CreateThread(NULL, 0, reader_thread, pipe_read, 0, NULL);
    if (!reader) {
        stop_reader();
        return FALSE;
    }
    return TRUE;
}

GpuInfo gpu_get_info(void)
{
    GpuInfo none = {0};

    if (!lock_ready) {
        InitializeCriticalSection(&lock);
        lock_ready = TRUE;
    }
    if (never_works) {
        return none;
    }

    /* Start nvidia-smi, or restart it if it stopped (e.g. driver update). */
    BOOL running = process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    if (!running) {
        DWORD now = GetTickCount();
        if (last_start_attempt == 0 || now - last_start_attempt > RETRY_MS) {
            last_start_attempt = now;
            stop_reader();
            start_reader();
        }
    }

    EnterCriticalSection(&lock);
    GpuInfo info = latest;
    BOOL fresh = latest.available && GetTickCount() - latest_time < STALE_MS;
    LeaveCriticalSection(&lock);

    return fresh ? info : none;
}

void gpu_shutdown(void)
{
    stop_reader();
    last_start_attempt = 0;
    if (lock_ready) {
        EnterCriticalSection(&lock);
        latest.available = FALSE;
        LeaveCriticalSection(&lock);
    }
}
