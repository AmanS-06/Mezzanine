#ifndef RENDER_H
#define RENDER_H

#include <windows.h>
#include "memory.h"
#include "gpu.h"
#include "network.h"
#include "disk.h"

/*
 * Corner roundness of the HUD (diameter of the corner curve, in pixels).
 * 16 = radius 8, which matches the rounded corners Windows 11 draws.
 */
#define HUD_CORNER_SIZE 16

/*
 * The width the layout was designed at. The height depends on which
 * stats are shown (hud_base_height). When the HUD is resized, everything
 * scales by width / HUD_BASE_WIDTH, and the height follows the width.
 */
#define HUD_BASE_WIDTH  340

/* Color themes. */
#define HUD_THEME_DARK   0
#define HUD_THEME_LIGHT  1
#define HUD_THEME_CUSTOM 2   /* your own background color */

/* Defaults for the color settings. */
#define HUD_DEFAULT_ACCENT     RGB(80, 200, 160)   /* teal */
#define HUD_DEFAULT_BACKGROUND RGB(16, 18, 26)     /* near-black */
#define HUD_DEFAULT_OPACITY    60                  /* percent */

/*
 * Everything that decides the HUD's colors.
 *
 * theme      : HUD_THEME_DARK, HUD_THEME_LIGHT or HUD_THEME_CUSTOM
 * background : background color, only used by HUD_THEME_CUSTOM.
 *              Text turns dark or light automatically to stay readable.
 * accent     : color of the filled part of the bars
 * opacity    : background opacity in percent (100 = solid, lower = more
 *              of the blurred desktop shows through)
 */
typedef struct {
    int      theme;
    COLORREF background;
    COLORREF accent;
    int      opacity;
} HudStyle;

/*
 * All readings the HUD shows. The show_* flags come from the settings;
 * a row is drawn only if it's turned on AND has data.
 */
typedef struct {
    double      cpu_usage;
    MemoryInfo  memory;

    BOOL        show_gpu;
    GpuInfo     gpu;

    BOOL        show_network;
    NetworkInfo network;

    BOOL        show_disk;
    DiskInfo    disk;

    BOOL        position_locked;   /* footer says "LOCKED" instead of "DRAG TO MOVE" */
} HudData;

/* Layout height (at HUD_BASE_WIDTH) needed to show `data`. */
int hud_base_height(const HudData *data);

/*
 * Draw the whole HUD into `hdc`.
 *
 * glass : TRUE if the window has the blur effect behind it. The
 *         background is then drawn semi-transparent; otherwise solid.
 */
void render_hud(
    HDC hdc,
    const RECT *rect,
    const HudData *data,
    const HudStyle *style,
    BOOL glass
);

#endif
