#ifndef DRAW_H
#define DRAW_H

/*
 * Small drawing toolkit shared by the HUD (render.c) and the Appearance
 * panel (appearance.c). Everything draws into a "Canvas": our own pixel
 * buffer with per-pixel transparency, copied to the window at the end.
 * See the long comment at the top of render.c for how it works.
 */

#include <windows.h>
#include "render.h"

/* A color plus opacity (0 = invisible, 255 = solid). */
typedef struct {
    BYTE r, g, b, a;
} Color;

/* The set of colors one look of the HUD uses. */
typedef struct {
    Color panel;    /* background tint over the blur */
    Color border;   /* thin outline */
    Color text;     /* main text */
    Color muted;    /* secondary text */
    Color accent;   /* filled part of the bars */
    Color track;    /* empty part of the bars */
} Theme;

typedef struct {
    int width;
    int height;
    DWORD *pixels;        /* premultiplied 0xAARRGGBB, top row first */
    HDC reference;        /* any DC, used to create temporary images */
} Canvas;

/* Turn the user's choices into actual colors. */
Theme build_theme(const HudStyle *style);

/* A 32-bit image we can access pixel by pixel. */
HBITMAP create_image(HDC reference, int width, int height, DWORD **pixels);

/* Paint `color` onto one pixel, `coverage` (0..1) of the way. */
void blend_pixel(DWORD *dst, Color color, double coverage);

/* Distance to a rounded rectangle's edge (negative = inside). */
double rounded_rect_distance(double px, double py,
                             double x, double y, double w, double h,
                             double radius);

/* Distance -> how much of a pixel is covered (0..1), for smooth edges. */
double coverage(double distance);

/*
 * Window background: rounded rectangle in `panel` with a 1 px `border`.
 * Fast (only the edges get the smooth-edge math). Canvas must be cleared.
 */
void fill_panel(Canvas *canvas, double radius, Color panel, Color border);

/* Smooth-edged filled rounded rectangle (radius = h/2 makes a pill/circle). */
void fill_rounded_rect(Canvas *canvas, int x, int y, int w, int h,
                       double radius, Color color);

/*
 * One line of smooth text, vertically centered in the box.
 * align: DT_LEFT, DT_CENTER or DT_RIGHT.
 */
void draw_text_aligned(Canvas *canvas, const wchar_t *text,
                       int x, int y, int width, int height,
                       Color color, int font_size, BOOL bold, UINT align);

#endif
