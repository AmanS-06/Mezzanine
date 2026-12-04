#ifndef CONFIG_H
#define CONFIG_H

#include <windows.h>
#include "render.h"

/*
 * Settings remembered between runs. Stored in a small text file:
 *   %APPDATA%\Mezzanine\settings.ini
 *
 * Position: if has_position is FALSE (first run, or the saved spot is no
 * longer on any screen), the HUD opens in the top-right corner.
 */
/* Screen corner the HUD is locked to (when position_locked). */
#define HUD_CORNER_NONE          0   /* locked wherever it was left */
#define HUD_CORNER_TOP_RIGHT     1
#define HUD_CORNER_TOP_LEFT      2
#define HUD_CORNER_BOTTOM_RIGHT  3
#define HUD_CORNER_BOTTOM_LEFT   4

typedef struct {
    int  width;
    int  height;
    BOOL size_locked;
    BOOL has_position;   /* x, y below are valid */
    int  x;              /* top-left corner, in screen pixels */
    int  y;
    BOOL position_locked;/* TRUE = can't be dragged around */
    int  corner;         /* HUD_CORNER_*: stays in that corner of the screen */
    BOOL always_on_top;
    HudStyle style;      /* theme, background, accent color, opacity */
    BOOL show_gpu;       /* which extra stats are on */
    BOOL show_network;
    BOOL show_disk;
} HudSettings;

/*
 * Read settings from the file. Fill `settings` with defaults first;
 * anything missing from the file keeps its default.
 */
void config_load(HudSettings *settings);

/* Write settings to the file (creates the folder if needed). */
void config_save(const HudSettings *settings);

#endif
