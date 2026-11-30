#include <windows.h>
#include <wchar.h>
#include "desktop.h"

/*
 * How this works:
 *
 * Lively draws its wallpaper inside the desktop window (class "Progman",
 * or "WorkerW" on older Windows builds). Normally Windows keeps that
 * window at the very bottom of the stack, so a window at HWND_BOTTOM
 * lands just above it: above Lively, below every app.
 *
 * Win+D (Show Desktop) is the exception: it brings the desktop window to
 * the FRONT. When that happens we move the HUD to sit just above the
 * raised desktop, so it stays visible. When you open an app again, the
 * app goes on top as usual and we drop back to the bottom.
 */

static BOOL topmost_mode = FALSE;
static BOOL dragging = FALSE;

/*
 * "Cloaked" windows are technically visible but hidden by Windows
 * (suspended Store apps, system UI). They don't cover anything, so we
 * ignore them. DwmGetWindowAttribute is loaded at runtime so we don't
 * need dwmapi headers/libs (older MinGW lacks them).
 */
typedef HRESULT (WINAPI *DwmGetWindowAttributeFn)(HWND, DWORD, PVOID, DWORD);

static DwmGetWindowAttributeFn dwm_get_attribute(void)
{
    static DwmGetWindowAttributeFn get_attribute = NULL;
    static BOOL loaded = FALSE;

    if (!loaded) {
        loaded = TRUE;
        HMODULE dwm = LoadLibraryW(L"dwmapi.dll");
        if (dwm) {
            get_attribute = (DwmGetWindowAttributeFn)(void *)
                GetProcAddress(dwm, "DwmGetWindowAttribute");
        }
    }
    return get_attribute;
}

static BOOL is_cloaked(HWND window)
{
    DwmGetWindowAttributeFn get_attribute = dwm_get_attribute();
    if (!get_attribute) {
        return FALSE;
    }

    DWORD cloaked = 0;
    return SUCCEEDED(get_attribute(window, 14 /* DWMWA_CLOAKED */,
                                   &cloaked, sizeof(cloaked)))
           && cloaked != 0;
}

/*
 * The part of the screen a window really paints. GetWindowRect includes
 * invisible resize borders (~7 px) on Windows 10/11; DWM knows the real
 * frame ("extended frame bounds").
 */
static void visible_rect(HWND window, RECT *rect)
{
    DwmGetWindowAttributeFn get_attribute = dwm_get_attribute();
    if (!get_attribute ||
        FAILED(get_attribute(window, 9 /* DWMWA_EXTENDED_FRAME_BOUNDS */,
                             rect, sizeof(*rect)))) {
        GetWindowRect(window, rect);
    }
}

/* Overlays like ours (e.g. GPU driver overlays): tool + no-activate. */
static BOOL is_overlay(HWND window)
{
    LONG style = GetWindowLongW(window, GWL_EXSTYLE);
    return (style & WS_EX_TOOLWINDOW) && (style & WS_EX_NOACTIVATE);
}

static BOOL is_desktop_window(HWND window)
{
    wchar_t name[32];

    if (!GetClassNameW(window, name, 32)) {
        return FALSE;
    }

    return wcscmp(name, L"Progman") == 0 || wcscmp(name, L"WorkerW") == 0;
}

/* Is a (visible) desktop window currently ABOVE the HUD? */
static HWND find_desktop_above(HWND self)
{
    HWND window = GetWindow(self, GW_HWNDPREV);

    while (window) {
        if (IsWindowVisible(window) && is_desktop_window(window)) {
            return window;
        }
        window = GetWindow(window, GW_HWNDPREV);
    }

    return NULL;
}

/*
 * Is an app window sitting between the HUD and the desktop below it?
 * (That would mean the HUD is wrongly covering that app.)
 * We stop at the first desktop window, and ignore minimized windows.
 */
static BOOL app_window_below(HWND self)
{
    HWND window = GetWindow(self, GW_HWNDNEXT);

    while (window) {
        if (is_desktop_window(window)) {
            return FALSE;       // reached the desktop: we are in place
        }
        if (IsWindowVisible(window) && !IsIconic(window) &&
            !is_cloaked(window) && !is_overlay(window)) {
            return TRUE;
        }
        window = GetWindow(window, GW_HWNDNEXT);
    }

    return FALSE;
}

/* Where the HUD should go in the stack right now. */
static HWND target_insert_after(HWND self)
{
    HWND desktop = find_desktop_above(self);

    if (!desktop) {
        return HWND_BOTTOM;     // normal case: just above the desktop
    }

    /* Desktop was raised (Win+D): go directly above it. */
    HWND above = GetWindow(desktop, GW_HWNDPREV);

    if (!above || (GetWindowLongW(above, GWL_EXSTYLE) & WS_EX_TOPMOST)) {
        return HWND_TOP;
    }

    return above;   // "insert after X" = place directly below X
}

void desktop_set_topmost(HWND hwnd, BOOL topmost)
{
    topmost_mode = topmost;

    /* HWND_BOTTOM also removes topmost status if it was set. */
    SetWindowPos(
        hwnd,
        topmost ? HWND_TOPMOST : HWND_BOTTOM,
        0, 0, 0, 0,
        SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE
    );

    if (!topmost) {
        desktop_update_layer(hwnd);
    }
}

BOOL desktop_is_topmost(void)
{
    return topmost_mode;
}

void desktop_set_dragging(BOOL is_dragging)
{
    dragging = is_dragging;
}

/* Is the HUD already exactly where it belongs in the stack? */
static BOOL is_in_place(HWND self)
{
    if (GetWindowLongW(self, GWL_EXSTYLE) & WS_EX_TOPMOST) {
        return FALSE;   // still topmost: needs to come down
    }

    return !find_desktop_above(self) && !app_window_below(self);
}

void desktop_on_pos_changing(WINDOWPOS *pos)
{
    if (topmost_mode) {
        return;
    }

    /* Plain moves/resizes (no z-order change) pass through untouched. */
    if (pos->flags & SWP_NOZORDER) {
        return;
    }

    /*
     * Windows wants to change our z-order (e.g. bring us forward because
     * you clicked us). If we're dragging, or already in the right spot,
     * just cancel the z-order part. Re-inserting the window would make
     * Windows redraw it, which is what caused the jitter while dragging.
     */
    if (dragging || is_in_place(pos->hwnd)) {
        pos->flags |= SWP_NOZORDER;
        return;
    }

    pos->hwndInsertAfter = target_insert_after(pos->hwnd);
}

BOOL desktop_is_covered(HWND hwnd)
{
    RECT mine;
    GetWindowRect(hwnd, &mine);

    /* Start with the HUD's whole area, then cut away every window on top. */
    HRGN uncovered = CreateRectRgnIndirect(&mine);
    if (!uncovered) {
        return FALSE;
    }

    BOOL covered = FALSE;
    for (HWND window = GetWindow(hwnd, GW_HWNDPREV);
         window;
         window = GetWindow(window, GW_HWNDPREV)) {

        if (!IsWindowVisible(window) || IsIconic(window) ||
            is_cloaked(window) || is_overlay(window)) {
            continue;
        }

        /*
         * See-through windows (layered / click-through, e.g. screen
         * overlays) may not actually hide us. Never count them, so we
         * can't stop updating while the HUD is in fact visible.
         */
        LONG ex = GetWindowLongW(window, GWL_EXSTYLE);
        if (ex & (WS_EX_LAYERED | WS_EX_TRANSPARENT)) {
            continue;
        }

        RECT r;
        visible_rect(window, &r);
        HRGN cover = CreateRectRgnIndirect(&r);
        if (!cover) {
            continue;
        }
        int left = CombineRgn(uncovered, uncovered, cover, RGN_DIFF);
        DeleteObject(cover);

        if (left == NULLREGION) {
            covered = TRUE;
            break;
        }
    }

    DeleteObject(uncovered);
    return covered;
}

void desktop_update_layer(HWND hwnd)
{
    /* Don't touch the layer mid-drag; we fix it once you let go. */
    if (topmost_mode || dragging) {
        return;
    }

    /* Only move when actually needed, so we don't fight other windows. */
    if (!is_in_place(hwnd)) {
        SetWindowPos(
            hwnd,
            target_insert_after(hwnd),
            0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE
        );
    }
}
