#include <windows.h>

#include "glass.h"

/*
 * SetWindowCompositionAttribute is an undocumented-but-stable function in
 * user32.dll (used by many apps for blur). Its types aren't in any
 * header, so we declare them here and load the function at runtime.
 */
typedef struct {
    int   AccentState;
    int   AccentFlags;
    DWORD GradientColor;
    int   AnimationId;
} AccentPolicy;

typedef struct {
    DWORD  Attribute;
    PVOID  Data;
    SIZE_T SizeOfData;
} WindowCompositionData;

typedef BOOL (WINAPI *SetWindowCompositionAttributeFn)(HWND, WindowCompositionData *);
typedef HRESULT (WINAPI *DwmSetWindowAttributeFn)(HWND, DWORD, LPCVOID, DWORD);

#define WCA_ACCENT_POLICY          19
#define ACCENT_ENABLE_BLURBEHIND   3   /* plain blur (smooth when dragging) */

/* DWM attribute values (Windows 11 SDK), defined here for older headers. */
#define HUD_DWMWA_WINDOW_CORNER_PREFERENCE 33
#define HUD_DWMWA_BORDER_COLOR             34
#define HUD_DWMWCP_ROUND                   2
#define HUD_DWMWA_COLOR_NONE               0xFFFFFFFE

BOOL glass_enable_blur(HWND hwnd)
{
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) {
        return FALSE;
    }

    SetWindowCompositionAttributeFn set_composition =
        (SetWindowCompositionAttributeFn)(void *)
        GetProcAddress(user32, "SetWindowCompositionAttribute");
    if (!set_composition) {
        return FALSE;
    }

    AccentPolicy accent = { ACCENT_ENABLE_BLURBEHIND, 0, 0, 0 };
    WindowCompositionData data = { WCA_ACCENT_POLICY, &accent, sizeof(accent) };

    return set_composition(hwnd, &data);
}

BOOL glass_round_corners(HWND hwnd)
{
    HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
    if (!dwm) {
        return FALSE;
    }

    DwmSetWindowAttributeFn set_attribute =
        (DwmSetWindowAttributeFn)(void *)
        GetProcAddress(dwm, "DwmSetWindowAttribute");
    if (!set_attribute) {
        return FALSE;
    }

    DWORD corners = HUD_DWMWCP_ROUND;
    if (FAILED(set_attribute(hwnd, HUD_DWMWA_WINDOW_CORNER_PREFERENCE,
                             &corners, sizeof(corners)))) {
        return FALSE;   // Windows 10: not supported
    }

    /* We draw our own border, so hide the one Windows adds. */
    DWORD border = HUD_DWMWA_COLOR_NONE;
    set_attribute(hwnd, HUD_DWMWA_BORDER_COLOR, &border, sizeof(border));

    return TRUE;
}
