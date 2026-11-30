#ifndef GLASS_H
#define GLASS_H

#include <windows.h>

/*
 * "Glass" effects provided by the Windows compositor (DWM).
 */

/*
 * Blur whatever is behind the window. After this, pixels the HUD draws
 * with partial transparency show the blurred background through them.
 * Returns FALSE if this Windows version doesn't support it.
 */
BOOL glass_enable_blur(HWND hwnd);

/*
 * Windows 11: let the system round the window corners (smooth,
 * anti-aliased, radius 8 px) and hide the system's own thin border.
 * Returns FALSE on Windows 10, where we fall back to cutting the shape
 * ourselves with a window region.
 */
BOOL glass_round_corners(HWND hwnd);

#endif
