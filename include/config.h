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
typedef struct {
    int  width;
    int  height;
    BOOL size_locked;
    BOOL has_position;   /* x, y below are valid */
    int  x;              /* top-left corner, in screen pixels */
    int  y;
    BOOL position_locked;/* TRUE = can't be dragged around */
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
