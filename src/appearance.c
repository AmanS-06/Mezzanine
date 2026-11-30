#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include <math.h>

#include "appearance.h"
#include "draw.h"
#include "glass.h"

/*
 * THE APPEARANCE PANEL
 *
 *   Appearance                         (x)
 *   THEME        [ Dark | Light | Custom ]
 *   BACKGROUND   o o o o o o o (+)
 *   ACCENT       o o o o o o o (+)
 *   OPACITY      ======O-------    60%
 *   -- color picker (only after clicking a (+)) --
 *   [ saturation / brightness square ]
 *   [ hue strip ]
 *   (o) #1E3A8A                     [Done]
 *
 * Everything is drawn by hand on a Canvas (like the HUD), so it gets the
 * same glass look, smooth edges and smooth text. Each clickable thing has
 * an ID (HIT_...); hit_test() says which one is under the mouse.
 */

#define APPEARANCE_CLASS L"MezzanineAppearanceClass"

/* Layout (pixels). */
#define PANEL_W       320
#define PAD           20
#define CONTENT_W     (PANEL_W - 2 * PAD)
#define SWATCH        24       /* swatch circle diameter */
#define SWATCH_COUNT  8        /* 7 presets + the (+) custom slot */
#define SWATCH_STEP   ((CONTENT_W - SWATCH) / (SWATCH_COUNT - 1))

#define CLOSE_SIZE    28
#define CLOSE_X       (PANEL_W - PAD - CLOSE_SIZE + 4)
#define CLOSE_Y       14
#define HEADER_H      56

#define THEME_LABEL_Y 60
#define SEG_Y         80
#define SEG_H         34
#define BG_LABEL_Y    128
#define BG_ROW_Y      150
#define AC_LABEL_Y    188
#define AC_ROW_Y      210
#define OP_LABEL_Y    248
#define SLIDER_Y      272      /* center line of the slider */
#define COLLAPSED_H   300

#define PICK_LABEL_Y  300
#define SV_Y          322
#define SV_H          140
#define HUE_Y         476
#define HUE_H         12
#define FOOT_Y        504
#define DONE_W        76
#define DONE_H        32
#define EXPANDED_H    (FOOT_Y + DONE_H + PAD)

/* Clickable things. */
enum {
    HIT_NONE = 0,
    HIT_CLOSE = 1,
    HIT_SEGMENT = 10,          /* + 0 Dark, 1 Light, 2 Custom */
    HIT_BG = 20,               /* + swatch index (7 = custom) */
    HIT_ACCENT = 40,           /* + swatch index (7 = custom) */
    HIT_SLIDER = 60,
    HIT_SV = 61,
    HIT_HUE = 62,
    HIT_DONE = 63
};

/* Which color the picker is editing. */
enum { EDIT_NONE, EDIT_BACKGROUND, EDIT_ACCENT };

static const COLORREF BG_PRESETS[SWATCH_COUNT - 1] = {
    RGB(16, 18, 26),     /* midnight */
    RGB(30, 41, 59),     /* slate    */
    RGB(30, 58, 138),    /* navy     */
    RGB(20, 70, 52),     /* forest   */
    RGB(72, 34, 84),     /* plum     */
    RGB(255, 214, 232),  /* blush    */
    RGB(240, 230, 212),  /* sand     */
};

static const COLORREF ACCENT_PRESETS[SWATCH_COUNT - 1] = {
    HUD_DEFAULT_ACCENT,  /* teal   */
    RGB(64, 156, 255),   /* blue   */
    RGB(160, 110, 255),  /* purple */
    RGB(255, 100, 170),  /* pink   */
    RGB(240, 80, 80),    /* red    */
    RGB(255, 150, 50),   /* orange */
    RGB(240, 200, 40),   /* yellow */
};

/* Panel state (only one panel at a time). */
static HWND panel = NULL;
static HWND hud_window = NULL;
static HudStyle *style = NULL;
static AppearanceChanged notify = NULL;
static BOOL glass = FALSE;
static BOOL system_corners = FALSE;

static int editing = EDIT_NONE;
static double pick_h = 0, pick_s = 0, pick_v = 0;  /* picker color (HSV) */
static int hover = HIT_NONE;
static int dragging = HIT_NONE;

/* ------------------------------------------------------------------ */
/* Color helpers                                                       */
/* ------------------------------------------------------------------ */

static Color solid(COLORREF c)
{
    Color out = { GetRValue(c), GetGValue(c), GetBValue(c), 255 };
    return out;
}

static Color rgba(int r, int g, int b, int a)
{
    Color out = { (BYTE)r, (BYTE)g, (BYTE)b, (BYTE)a };
    return out;
}

/* Hue 0..360, saturation/value 0..1  ->  RGB. */
static COLORREF hsv_to_rgb(double h, double s, double v)
{
    double c = v * s;
    double hp = fmod(h / 60.0, 6.0);
    double x = c * (1 - fabs(fmod(hp, 2.0) - 1));
    double r = 0, g = 0, b = 0;

    if      (hp < 1) { r = c; g = x; }
    else if (hp < 2) { r = x; g = c; }
    else if (hp < 3) { g = c; b = x; }
    else if (hp < 4) { g = x; b = c; }
    else if (hp < 5) { r = x; b = c; }
    else             { r = c; b = x; }

    double m = v - c;
    return RGB((int)((r + m) * 255 + 0.5),
               (int)((g + m) * 255 + 0.5),
               (int)((b + m) * 255 + 0.5));
}

static void rgb_to_hsv(COLORREF color, double *h, double *s, double *v)
{
    double r = GetRValue(color) / 255.0;
    double g = GetGValue(color) / 255.0;
    double b = GetBValue(color) / 255.0;
    double max = r > g ? (r > b ? r : b) : (g > b ? g : b);
    double min = r < g ? (r < b ? r : b) : (g < b ? g : b);
    double d = max - min;

    *v = max;
    *s = max > 0 ? d / max : 0;

    if (d <= 0) {
        return;          /* gray: keep the previous hue */
    }
    if (max == r)      *h = 60 * fmod((g - b) / d, 6.0);
    else if (max == g) *h = 60 * ((b - r) / d + 2);
    else               *h = 60 * ((r - g) / d + 4);
    if (*h < 0) *h += 360;
}

/* The color currently being edited by the picker. */
static COLORREF *edited_color(void)
{
    if (editing == EDIT_BACKGROUND) return &style->background;
    if (editing == EDIT_ACCENT)     return &style->accent;
    return NULL;
}

static int preset_index(const COLORREF *presets, COLORREF color)
{
    for (int i = 0; i < SWATCH_COUNT - 1; i++) {
        if (presets[i] == color) return i;
    }
    return -1;
}

/* ------------------------------------------------------------------ */
/* Drawing                                                             */
/* ------------------------------------------------------------------ */

/* A circle outline `thickness` px wide, centered on (cx, cy). */
static void draw_ring(Canvas *canvas, double cx, double cy, double diameter,
                      double thickness, Color color)
{
    double r = diameter / 2;
    int x0 = (int)(cx - r - 1), x1 = (int)(cx + r + 2);
    int y0 = (int)(cy - r - 1), y1 = (int)(cy + r + 2);

    for (int py = y0; py < y1; py++) {
        if (py < 0 || py >= canvas->height) continue;
        for (int px = x0; px < x1; px++) {
            if (px < 0 || px >= canvas->width) continue;
            double dx = px + 0.5 - cx, dy = py + 0.5 - cy;
            double d = sqrt(dx * dx + dy * dy) - r;
            double c = coverage(d) - coverage(d + thickness);
            if (c > 0) {
                blend_pixel(&canvas->pixels[py * canvas->width + px], color, c);
            }
        }
    }
}

static void fill_circle(Canvas *canvas, double cx, double cy, double diameter,
                        Color color)
{
    int d = (int)(diameter + 0.5);
    fill_rounded_rect(canvas, (int)(cx - diameter / 2 + 0.5),
                      (int)(cy - diameter / 2 + 0.5), d, d, d / 2.0, color);
}

/* A slider/picker handle: soft shadow + white dot + optional color inside. */
static void draw_knob(Canvas *canvas, double cx, double cy, const Color *inside)
{
    fill_circle(canvas, cx, cy + 1, 20, rgba(0, 0, 0, 70));
    fill_circle(canvas, cx, cy, 18, rgba(255, 255, 255, 255));
    if (inside) {
        fill_circle(canvas, cx, cy, 12, *inside);
    }
}

/* Small gray capital label above a section. */
static void draw_label(Canvas *canvas, const Theme *t, const wchar_t *text, int y)
{
    draw_text_aligned(canvas, text, PAD, y, CONTENT_W, 16,
                      t->muted, 10, TRUE, DT_LEFT);
}

static int swatch_center_x(int i)
{
    return PAD + SWATCH / 2 + i * SWATCH_STEP;
}

/*
 * A row of color swatches plus the (+) slot.
 * selected = index of the selected swatch (-1 = none, 7 = custom slot).
 */
static void draw_swatch_row(Canvas *canvas, const Theme *t, int row_y,
                            const COLORREF *presets, int hit_base,
                            int selected, COLORREF custom_color)
{
    double cy = row_y + SWATCH / 2.0;

    for (int i = 0; i < SWATCH_COUNT; i++) {
        double cx = swatch_center_x(i);
        BOOL is_custom = (i == SWATCH_COUNT - 1);

        if (is_custom) {
            if (selected == i) {
                /* Your own color, with a + on top. */
                fill_circle(canvas, cx, cy, SWATCH, solid(custom_color));
            } else {
                draw_ring(canvas, cx, cy, SWATCH, 1.5, t->muted);
            }
            Color plus = t->text;
            if (selected == i) {
                double lum = 0.299 * GetRValue(custom_color) +
                             0.587 * GetGValue(custom_color) +
                             0.114 * GetBValue(custom_color);
                plus = lum > 150 ? rgba(20, 20, 20, 255) : rgba(255, 255, 255, 255);
            }
            draw_text_aligned(canvas, L"+", (int)cx - 12, (int)cy - 13, 24, 24,
                              plus, 15, FALSE, DT_CENTER);
        } else {
            fill_circle(canvas, cx, cy, SWATCH, solid(presets[i]));
            /* Thin edge so very light/dark swatches don't vanish. */
            draw_ring(canvas, cx, cy, SWATCH, 1, t->border);
        }

        if (selected == i) {
            draw_ring(canvas, cx, cy, SWATCH + 8, 2, t->text);
        } else if (hover == hit_base + i) {
            draw_ring(canvas, cx, cy, SWATCH + 8, 1.5, t->muted);
        }
    }
}

static void draw_segments(Canvas *canvas, const Theme *t, BOOL light_ui)
{
    static const wchar_t *names[3] = { L"Dark", L"Light", L"Custom" };

    fill_rounded_rect(canvas, PAD, SEG_Y, CONTENT_W, SEG_H, 9, t->track);

    int seg_w = CONTENT_W / 3;
    for (int i = 0; i < 3; i++) {
        int x = PAD + i * seg_w;
        BOOL selected = (style->theme == i);

        if (selected) {
            Color pill = light_ui ? rgba(255, 255, 255, 235)
                                  : rgba(255, 255, 255, 46);
            fill_rounded_rect(canvas, x + 3, SEG_Y + 3, seg_w - 6, SEG_H - 6, 7, pill);
        } else if (hover == HIT_SEGMENT + i) {
            Color pill = light_ui ? rgba(255, 255, 255, 110)
                                  : rgba(255, 255, 255, 18);
            fill_rounded_rect(canvas, x + 3, SEG_Y + 3, seg_w - 6, SEG_H - 6, 7, pill);
        }

        draw_text_aligned(canvas, names[i], x, SEG_Y, seg_w, SEG_H,
                          selected ? t->text : t->muted, 12, selected, DT_CENTER);
    }
}

static void draw_slider(Canvas *canvas, const Theme *t)
{
    double fraction = (style->opacity - 10) / 90.0;
    int fill = (int)(CONTENT_W * fraction + 0.5);

    fill_rounded_rect(canvas, PAD, SLIDER_Y - 3, CONTENT_W, 6, 3, t->track);
    fill_rounded_rect(canvas, PAD, SLIDER_Y - 3, fill < 6 ? 6 : fill, 6, 3, t->accent);
    draw_knob(canvas, PAD + fill, SLIDER_Y, NULL);
}

static void draw_picker(Canvas *canvas, const Theme *t, BOOL light_ui)
{
    draw_label(canvas, t,
               editing == EDIT_BACKGROUND ? L"CUSTOM BACKGROUND" : L"CUSTOM ACCENT",
               PICK_LABEL_Y);

    /* Saturation (left->right) / brightness (bottom->top) square. */
    for (int py = SV_Y; py < SV_Y + SV_H; py++) {
        double v = 1.0 - (py - SV_Y) / (double)(SV_H - 1);
        for (int px = PAD; px < PAD + CONTENT_W; px++) {
            double d = rounded_rect_distance(px + 0.5, py + 0.5,
                                             PAD, SV_Y, CONTENT_W, SV_H, 8);
            double c = coverage(d);
            if (c <= 0) continue;
            double s = (px - PAD) / (double)(CONTENT_W - 1);
            blend_pixel(&canvas->pixels[py * canvas->width + px],
                        solid(hsv_to_rgb(pick_h, s, v)), c);
        }
    }

    /* Hue strip (rainbow). */
    for (int py = HUE_Y; py < HUE_Y + HUE_H; py++) {
        for (int px = PAD; px < PAD + CONTENT_W; px++) {
            double d = rounded_rect_distance(px + 0.5, py + 0.5,
                                             PAD, HUE_Y, CONTENT_W, HUE_H, HUE_H / 2.0);
            double c = coverage(d);
            if (c <= 0) continue;
            double h = 360.0 * (px - PAD) / (CONTENT_W - 1);
            blend_pixel(&canvas->pixels[py * canvas->width + px],
                        solid(hsv_to_rgb(h, 1, 1)), c);
        }
    }

    COLORREF current = hsv_to_rgb(pick_h, pick_s, pick_v);
    Color current_c = solid(current);
    Color hue_c = solid(hsv_to_rgb(pick_h, 1, 1));

    draw_knob(canvas, PAD + pick_s * (CONTENT_W - 1),
              SV_Y + (1 - pick_v) * (SV_H - 1), &current_c);
    draw_knob(canvas, PAD + pick_h / 360.0 * (CONTENT_W - 1),
              HUE_Y + HUE_H / 2.0, &hue_c);

    /* Footer: preview dot, hex code, Done button. */
    double cy = FOOT_Y + DONE_H / 2.0;
    fill_circle(canvas, PAD + 14, cy, 28, current_c);
    draw_ring(canvas, PAD + 14, cy, 28, 1, t->border);

    wchar_t hex[16];
    _snwprintf(hex, 15, L"#%02X%02X%02X",
               GetRValue(current), GetGValue(current), GetBValue(current));
    hex[15] = L'\0';
    draw_text_aligned(canvas, hex, PAD + 38, FOOT_Y, 120, DONE_H,
                      t->text, 13, TRUE, DT_LEFT);

    int done_x = PANEL_W - PAD - DONE_W;
    Color button = t->accent;
    if (hover == HIT_DONE) {
        button.a = 215;
    }
    fill_rounded_rect(canvas, done_x, FOOT_Y, DONE_W, DONE_H, 8, button);

    double lum = 0.299 * t->accent.r + 0.587 * t->accent.g + 0.114 * t->accent.b;
    Color label = lum > 150 ? rgba(15, 18, 24, 255) : rgba(255, 255, 255, 255);
    draw_text_aligned(canvas, L"Done", done_x, FOOT_Y, DONE_W, DONE_H,
                      label, 12, TRUE, DT_CENTER);
    (void)light_ui;
}

static void draw_everything(Canvas *canvas)
{
    /* The panel is a bit more solid than the HUD so it's always readable. */
    HudStyle look = *style;
    if (look.opacity < 80) look.opacity = 80;
    if (!glass) look.opacity = 100;
    Theme t = build_theme(&look);

    /* Is the panel itself light (dark text) or dark (light text)? */
    BOOL light_ui = t.text.r < 128;

    /* Background + 1 px border, rounded like the HUD. */
    fill_panel(canvas, HUD_CORNER_SIZE / 2.0, t.panel, t.border);

    /* Header. */
    draw_text_aligned(canvas, L"Appearance", PAD, 14, 200, 28,
                      t.text, 16, TRUE, DT_LEFT);
    if (hover == HIT_CLOSE) {
        fill_circle(canvas, CLOSE_X + CLOSE_SIZE / 2.0, CLOSE_Y + CLOSE_SIZE / 2.0,
                    CLOSE_SIZE, t.track);
    }
    draw_text_aligned(canvas, L"\x00D7", CLOSE_X, CLOSE_Y - 1, CLOSE_SIZE, CLOSE_SIZE,
                      hover == HIT_CLOSE ? t.text : t.muted, 18, FALSE, DT_CENTER);

    /* Theme. */
    draw_label(canvas, &t, L"THEME", THEME_LABEL_Y);
    draw_segments(canvas, &t, light_ui);

    /* Background swatches: selected only when the Custom theme is on. */
    draw_label(canvas, &t, L"BACKGROUND", BG_LABEL_Y);
    int bg_sel = -1;
    if (style->theme == HUD_THEME_CUSTOM) {
        bg_sel = preset_index(BG_PRESETS, style->background);
        if (bg_sel < 0 || editing == EDIT_BACKGROUND) bg_sel = SWATCH_COUNT - 1;
    }
    draw_swatch_row(canvas, &t, BG_ROW_Y, BG_PRESETS, HIT_BG,
                    bg_sel, style->background);

    /* Accent swatches. */
    draw_label(canvas, &t, L"ACCENT", AC_LABEL_Y);
    int ac_sel = preset_index(ACCENT_PRESETS, style->accent);
    if (ac_sel < 0 || editing == EDIT_ACCENT) ac_sel = SWATCH_COUNT - 1;
    draw_swatch_row(canvas, &t, AC_ROW_Y, ACCENT_PRESETS, HIT_ACCENT,
                    ac_sel, style->accent);

    /* Opacity. */
    draw_label(canvas, &t, L"BACKGROUND OPACITY", OP_LABEL_Y);
    wchar_t value[16];
    _snwprintf(value, 15, L"%d%%", style->opacity);
    value[15] = L'\0';
    draw_text_aligned(canvas, value, PAD, OP_LABEL_Y, CONTENT_W, 16,
                      t.text, 11, TRUE, DT_RIGHT);
    draw_slider(canvas, &t);

    if (editing != EDIT_NONE) {
        draw_picker(canvas, &t, light_ui);
    }
}

static void paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);

    RECT rc;
    GetClientRect(hwnd, &rc);

    Canvas canvas;
    canvas.width = rc.right;
    canvas.height = rc.bottom;
    canvas.reference = hdc;

    HBITMAP image = create_image(hdc, canvas.width, canvas.height, &canvas.pixels);
    if (image) {
        HDC image_dc = CreateCompatibleDC(hdc);
        HGDIOBJ old = SelectObject(image_dc, image);

        ZeroMemory(canvas.pixels, (size_t)canvas.width * canvas.height * sizeof(DWORD));
        draw_everything(&canvas);
        BitBlt(hdc, 0, 0, canvas.width, canvas.height, image_dc, 0, 0, SRCCOPY);

        SelectObject(image_dc, old);
        DeleteDC(image_dc);
        DeleteObject(image);
    }

    EndPaint(hwnd, &ps);
}

/* ------------------------------------------------------------------ */
/* Interaction                                                         */
/* ------------------------------------------------------------------ */

static BOOL inside(int x, int y, int left, int top, int w, int h)
{
    return x >= left && x < left + w && y >= top && y < top + h;
}

/* What's under the point (client coordinates)? */
static int hit_test(int x, int y)
{
    if (inside(x, y, CLOSE_X, CLOSE_Y, CLOSE_SIZE, CLOSE_SIZE)) return HIT_CLOSE;

    if (inside(x, y, PAD, SEG_Y, CONTENT_W, SEG_H)) {
        int i = (x - PAD) / (CONTENT_W / 3);
        return HIT_SEGMENT + (i > 2 ? 2 : i);
    }

    int rows[2] = { BG_ROW_Y, AC_ROW_Y };
    int bases[2] = { HIT_BG, HIT_ACCENT };
    for (int r = 0; r < 2; r++) {
        for (int i = 0; i < SWATCH_COUNT; i++) {
            int cx = swatch_center_x(i);
            if (inside(x, y, cx - 15, rows[r] - 4, 30, SWATCH + 8)) {
                return bases[r] + i;
            }
        }
    }

    if (inside(x, y, PAD - 10, SLIDER_Y - 12, CONTENT_W + 20, 24)) return HIT_SLIDER;

    if (editing != EDIT_NONE) {
        if (inside(x, y, PAD, SV_Y, CONTENT_W, SV_H)) return HIT_SV;
        if (inside(x, y, PAD - 10, HUE_Y - 6, CONTENT_W + 20, HUE_H + 12)) return HIT_HUE;
        if (inside(x, y, PANEL_W - PAD - DONE_W, FOOT_Y, DONE_W, DONE_H)) return HIT_DONE;
    }

    return HIT_NONE;
}

static void redraw(void)
{
    InvalidateRect(panel, NULL, FALSE);
}

/* Something changed: update the HUD (and save if the change is final). */
static void changed(BOOL save)
{
    if (notify) notify(save);
    redraw();
}

static void update_shape(HWND hwnd, int w, int h)
{
    if (!system_corners) {
        SetWindowRgn(hwnd, CreateRoundRectRgn(0, 0, w + 1, h + 1,
                                              HUD_CORNER_SIZE, HUD_CORNER_SIZE), TRUE);
    }
}

/* Open/close the color picker part (the panel grows/shrinks). */
static void set_editing(int what)
{
    editing = what;

    COLORREF *color = edited_color();
    if (color) {
        rgb_to_hsv(*color, &pick_h, &pick_s, &pick_v);
    }

    int h = (editing == EDIT_NONE) ? COLLAPSED_H : EXPANDED_H;
    SetWindowPos(panel, NULL, 0, 0, PANEL_W, h,
                 SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    update_shape(panel, PANEL_W, h);
    redraw();
}

static double clamp01(double value)
{
    return value < 0 ? 0 : (value > 1 ? 1 : value);
}

/* Mouse is pressed/dragging on a slider-like control at (x, y). */
static void drag_to(int target, int x, int y)
{
    if (target == HIT_SLIDER) {
        double f = clamp01((x - PAD) / (double)CONTENT_W);
        int opacity = 10 + (int)(f * 90 + 0.5);
        if (opacity != style->opacity) {
            style->opacity = opacity;
            changed(FALSE);
        }
        return;
    }

    COLORREF *color = edited_color();
    if (!color) return;

    if (target == HIT_SV) {
        pick_s = clamp01((x - PAD) / (double)(CONTENT_W - 1));
        pick_v = 1 - clamp01((y - SV_Y) / (double)(SV_H - 1));
    } else if (target == HIT_HUE) {
        pick_h = 360.0 * clamp01((x - PAD) / (double)(CONTENT_W - 1));
        if (pick_h >= 360) pick_h = 359.9;
    } else {
        return;
    }

    *color = hsv_to_rgb(pick_h, pick_s, pick_v);
    changed(FALSE);
}

static void click(int item)
{
    if (item == HIT_CLOSE) {
        DestroyWindow(panel);
    } else if (item >= HIT_SEGMENT && item <= HIT_SEGMENT + 2) {
        style->theme = item - HIT_SEGMENT;
        if (style->theme != HUD_THEME_CUSTOM && editing == EDIT_BACKGROUND) {
            set_editing(EDIT_NONE);
        }
        changed(TRUE);
    } else if (item >= HIT_BG && item < HIT_BG + SWATCH_COUNT) {
        int i = item - HIT_BG;
        style->theme = HUD_THEME_CUSTOM;
        if (i == SWATCH_COUNT - 1) {
            set_editing(editing == EDIT_BACKGROUND ? EDIT_NONE : EDIT_BACKGROUND);
        } else {
            style->background = BG_PRESETS[i];
            if (editing == EDIT_BACKGROUND) set_editing(EDIT_BACKGROUND);
        }
        changed(TRUE);
    } else if (item >= HIT_ACCENT && item < HIT_ACCENT + SWATCH_COUNT) {
        int i = item - HIT_ACCENT;
        if (i == SWATCH_COUNT - 1) {
            set_editing(editing == EDIT_ACCENT ? EDIT_NONE : EDIT_ACCENT);
        } else {
            style->accent = ACCENT_PRESETS[i];
            if (editing == EDIT_ACCENT) set_editing(EDIT_ACCENT);
        }
        changed(TRUE);
    } else if (item == HIT_DONE) {
        set_editing(EDIT_NONE);
    }
}

static LRESULT CALLBACK PanelProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam)
{
    switch (msg)
    {
        case WM_PAINT:
            paint(hwnd);
            return 0;

        case WM_ERASEBKGND:
            return 1;

        case WM_NCHITTEST:
        {
            /* The header (except the close button) moves the panel. */
            POINT p = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
            ScreenToClient(hwnd, &p);
            if (p.y < HEADER_H && hit_test(p.x, p.y) != HIT_CLOSE) {
                return HTCAPTION;
            }
            return HTCLIENT;
        }

        case WM_SETCURSOR:
            if (LOWORD(lParam) == HTCLIENT && hover != HIT_NONE) {
                SetCursor(LoadCursorW(NULL, (LPCWSTR)IDC_HAND));
                return TRUE;
            }
            break;

        case WM_MOUSEMOVE:
        {
            int x = (short)LOWORD(lParam), y = (short)HIWORD(lParam);

            if (dragging != HIT_NONE) {
                drag_to(dragging, x, y);
                return 0;
            }

            int now = hit_test(x, y);
            if (now != hover) {
                hover = now;
                redraw();
            }

            /* Ask for WM_MOUSELEAVE so hover effects clear on exit. */
            TRACKMOUSEEVENT track = { sizeof(track), TME_LEAVE, hwnd, 0 };
            TrackMouseEvent(&track);
            return 0;
        }

        case WM_MOUSELEAVE:
            if (hover != HIT_NONE) {
                hover = HIT_NONE;
                redraw();
            }
            return 0;

        case WM_LBUTTONDOWN:
        {
            int x = (short)LOWORD(lParam), y = (short)HIWORD(lParam);
            int item = hit_test(x, y);

            if (item == HIT_SLIDER || item == HIT_SV || item == HIT_HUE) {
                dragging = item;
                SetCapture(hwnd);
                drag_to(item, x, y);
            } else if (item != HIT_NONE) {
                click(item);
            }
            return 0;
        }

        case WM_LBUTTONUP:
            if (dragging != HIT_NONE) {
                dragging = HIT_NONE;
                ReleaseCapture();
                changed(TRUE);              /* drag finished: save */
            }
            return 0;

        case WM_CAPTURECHANGED:
            dragging = HIT_NONE;
            return 0;

        case WM_KEYDOWN:
            if (wParam == VK_ESCAPE) {
                if (editing != EDIT_NONE) set_editing(EDIT_NONE);
                else DestroyWindow(hwnd);
            }
            return 0;

        case WM_ACTIVATE:
            /* Clicking anywhere else closes the panel, like a flyout. */
            if (LOWORD(wParam) == WA_INACTIVE && dragging == HIT_NONE) {
                PostMessageW(hwnd, WM_CLOSE, 0, 0);
            }
            return 0;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            if (notify) notify(TRUE);       /* make sure everything is saved */
            panel = NULL;
            editing = EDIT_NONE;
            hover = HIT_NONE;
            dragging = HIT_NONE;
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

/* ------------------------------------------------------------------ */
/* Opening                                                             */
/* ------------------------------------------------------------------ */

void appearance_open(HINSTANCE instance, HWND hud, HudStyle *hud_style,
                     AppearanceChanged on_change)
{
    if (panel) {                       /* already open: just bring it up */
        SetForegroundWindow(panel);
        return;
    }

    hud_window = hud;
    style = hud_style;
    notify = on_change;

    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = PanelProc;
    wc.hInstance = instance;
    wc.lpszClassName = APPEARANCE_CLASS;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    RegisterClassExW(&wc);             /* fails harmlessly the 2nd time */

    /* Place it next to the HUD: to its left, or below if there's no room. */
    RECT work, hud_rect;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    GetWindowRect(hud, &hud_rect);

    int x = hud_rect.left - PANEL_W - 12;
    int y = hud_rect.top;
    if (x < work.left) {
        x = hud_rect.right - PANEL_W;
        y = hud_rect.bottom + 12;
    }
    if (x < work.left) x = work.left;
    if (y + EXPANDED_H > work.bottom) y = work.bottom - EXPANDED_H;
    if (y < work.top) y = work.top;

    panel = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,   /* no taskbar button, on top */
        APPEARANCE_CLASS, L"Appearance", WS_POPUP,
        x, y, PANEL_W, COLLAPSED_H,
        NULL, NULL, instance, NULL);
    if (!panel) {
        return;
    }

    glass = glass_enable_blur(panel);
    system_corners = glass_round_corners(panel);
    if (system_corners) {
        SetWindowRgn(panel, NULL, FALSE);
    } else {
        update_shape(panel, PANEL_W, COLLAPSED_H);
    }

    ShowWindow(panel, SW_SHOW);
    SetForegroundWindow(panel);
    UpdateWindow(panel);
}
