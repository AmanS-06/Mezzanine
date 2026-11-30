#include <windows.h>

#include "window.h"

/*
 * Program entry point.
 *
 * WinMain (instead of wWinMain) works on every MinGW version without
 * needing the -municode flag. The command line is not used anyway.
 */
int WINAPI WinMain(
    HINSTANCE instance,
    HINSTANCE previous_instance,
    LPSTR command_line,
    int show_command
)
{
    (void)previous_instance;
    (void)command_line;

    /*
     * 0. Only one HUD at a time. A named mutex can exist only once
     *    system-wide, so if it already exists, a HUD is running. Then we
     *    just ask that HUD to show itself (e.g. out of the tray) and quit.
     *    This makes clicking a pinned taskbar icon behave nicely.
     */
    HANDLE single_instance = CreateMutexW(NULL, FALSE, L"Mezzanine.SingleInstance");

    if (single_instance && GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND running = FindWindowW(HUD_CLASS_NAME, NULL);
        if (running) {
            PostMessageW(running, WM_HUD_SHOW, 0, 0);
        }
        CloseHandle(single_instance);
        return 0;
    }

    // 1. Create the HUD window (it places itself on the desktop layer).
    HWND hwnd = window_create(instance, show_command);

    if (!hwnd) {
        MessageBoxW(
            NULL,
            L"Failed to create the HUD window.",
            L"Mezzanine Error",
            MB_ICONERROR | MB_OK
        );
        return 1;
    }

    // 2. Run the Windows message loop until WM_QUIT.
    MSG msg;

    while (TRUE)
    {
        BOOL result = GetMessageW(&msg, NULL, 0, 0);

        if (result == 0) {
            break;          // WM_QUIT
        }

        if (result == -1) {
            return 1;       // error
        }

        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    return (int)msg.wParam;
}
