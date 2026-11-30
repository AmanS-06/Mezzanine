#ifndef DESKTOP_H
#define DESKTOP_H

#include <windows.h>

/*
 * Window layering.
 *
 * Normal mode : the HUD sits just above the desktop (Lively wallpaper +
 *               icons) and below every application window.
 * Topmost mode: the HUD floats above everything.
 */

/* Switch between normal (desktop) mode and topmost mode. */
void desktop_set_topmost(HWND hwnd, BOOL topmost);

/* TRUE if currently in topmost mode. */
BOOL desktop_is_topmost(void);

/*
 * Call from WM_WINDOWPOSCHANGING. Windows tries to bring a window forward
 * when you click or drag it; this redirects it to the desktop layer.
 */
void desktop_on_pos_changing(WINDOWPOS *pos);

/*
 * Call regularly (timer) and whenever the foreground window changes.
 * Fixes the layer if something moved the desktop above the HUD
 * (e.g. Win+D / Show Desktop) or left an app window below it.
 */
void desktop_update_layer(HWND hwnd);

/*
 * Tell the layer code a drag is in progress (WM_ENTERSIZEMOVE) or
 * finished (WM_EXITSIZEMOVE). While dragging, the layer is left alone
 * so the window moves smoothly.
 */
void desktop_set_dragging(BOOL is_dragging);

/*
 * TRUE if other windows completely hide the HUD right now, so redrawing
 * it would be wasted work. See-through windows never count as covering.
 */
BOOL desktop_is_covered(HWND hwnd);

#endif
