
#ifndef WINDOW_H
#define WINDOW_H

#include <windows.h>

#define HUD_TIMER_ID 1
#define HUD_REFRESH_MS 1000

// Fast timer that keeps the HUD on the right layer (e.g. after Win+D).
#define LAYER_TIMER_ID 2
#define LAYER_CHECK_MS 250

// Window class name (also used to find an already-running HUD).
#define HUD_CLASS_NAME L"MezzanineWindowClass"

// Sent by a second launch to the running HUD: "show yourself".
#define WM_HUD_SHOW (WM_APP + 2)

HWND window_create(HINSTANCE instance, int show_command);

#endif
