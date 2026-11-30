#ifndef APPEARANCE_H
#define APPEARANCE_H

#include <windows.h>
#include "render.h"

/*
 * The "Appearance" panel: a small glass window for choosing the theme,
 * background color, accent color and background opacity, with a
 * built-in color picker. Changes show on the HUD immediately.
 *
 * style     : the HUD's style; the panel edits it directly.
 * on_change : called after every change. save = TRUE when the change is
 *             final (click released), so it's a good moment to write the
 *             settings file; FALSE while a slider is still being dragged.
 */
typedef void (*AppearanceChanged)(BOOL save);

void appearance_open(HINSTANCE instance, HWND hud, HudStyle *style,
                     AppearanceChanged on_change);

#endif
