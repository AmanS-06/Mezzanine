#ifndef TRAY_H
#define TRAY_H

#include <windows.h>

/*
 * System tray (notification area) icon.
 *
 * Windows tells us about clicks on the icon by sending this message to
 * our window. lParam holds the mouse message (WM_RBUTTONUP, ...).
 */
#define WM_TRAYICON (WM_APP + 1)

/* Add the icon to the tray. tip = text shown when hovering. */
BOOL tray_add(HWND hwnd, HICON icon, const wchar_t *tip);

/* Add it again after Explorer restarts (it forgets all tray icons). */
void tray_readd(void);

/* Remove the icon (call before exiting). */
void tray_remove(void);

#endif
