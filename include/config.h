#ifndef CONFIG_H
#define CONFIG_H

#include <windows.h>
#include "render.h"

/*
 * Settings remembered between runs. Stored in a small text file:
 *   %APPDATA%\DesktopHUD\settings.ini
 *
 * Position is NOT saved on purpose: the HUD always opens top-right.
 */
typedef struct {
    int  width;
    int  height;
    BOOL size_locked;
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
