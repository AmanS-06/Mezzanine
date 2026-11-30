#include <windows.h>
#include <shellapi.h>

#include "tray.h"

static NOTIFYICONDATAW tray_data;
static BOOL tray_added = FALSE;

BOOL tray_add(HWND hwnd, HICON icon, const wchar_t *tip)
{
    ZeroMemory(&tray_data, sizeof(tray_data));

    tray_data.cbSize = sizeof(tray_data);
    tray_data.hWnd = hwnd;                    // who gets the click messages
    tray_data.uID = 1;                        // our icon's ID (we only have one)
    tray_data.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    tray_data.uCallbackMessage = WM_TRAYICON;
    tray_data.hIcon = icon;
    lstrcpynW(tray_data.szTip, tip,
              sizeof(tray_data.szTip) / sizeof(tray_data.szTip[0]));

    tray_added = Shell_NotifyIconW(NIM_ADD, &tray_data);
    return tray_added;
}

void tray_readd(void)
{
    if (tray_data.hWnd) {
        tray_added = Shell_NotifyIconW(NIM_ADD, &tray_data);
    }
}

void tray_remove(void)
{
    if (tray_added) {
        Shell_NotifyIconW(NIM_DELETE, &tray_data);
        tray_added = FALSE;
    }
}
