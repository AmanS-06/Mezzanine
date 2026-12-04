#include <windows.h>
#include <stdio.h>
#include <wchar.h>
#include <math.h>

#include "render.h"
#include "draw.h"

/*
 * HOW DRAWING WORKS
 *
 * For the glass effect, every pixel needs its own transparency (alpha):
 * the background is partly see-through, text and bars are solid.
 * Normal GDI drawing can't do that (it wipes the alpha channel), so we
 * draw into our own pixel buffer ("canvas") and copy it to the window
 * at the end.
 *
 *  - Shapes (panel, border, bars) are computed pixel by pixel, with
 *    smooth (anti-aliased) rounded edges.
 *  - Text is drawn by GDI in white onto a separate black "mask" image;
 *    how white each mask pixel is tells us how much text covers it.
 *    We then paint the real text color onto the canvas using that.
 *    The mask is drawn TEXT_SUPERSAMPLE times larger and then shrunk
 *    down (averaging blocks of pixels). GDI turns smoothing off for
 *    small text, which looked pixelated; drawing big and shrinking
 *    gives smooth edges at every size.
 *
 * Pixels are stored "premultiplied": color values are already scaled by
 * alpha. That's the format Windows expects for transparent windows.
 */

/*
 * Format text into a fixed-size wide-char buffer.
 * _snwprintf works on both old MinGW and MinGW-w64. It does not always
 * add the final L'\0', so we add it ourselves.
 */
#define FORMAT_TEXT(buffer, ...)                                        \
    do {                                                                \
        size_t count_ = sizeof(buffer) / sizeof((buffer)[0]);           \
        _snwprintf((buffer), count_ - 1, __VA_ARGS__);                  \
        (buffer)[count_ - 1] = L'\0';                                   \
    } while (0)

/* ------------------------------------------------------------------ */
/* Themes                                                              */
/* ------------------------------------------------------------------ */

/* Color, Theme and Canvas are defined in draw.h. */

static const Theme THEMES[2] = {
    /* HUD_THEME_DARK */
    {
        { 16,  18,  26, 150 },
        { 255, 255, 255, 50 },
        { 242, 245, 250, 255 },
        { 170, 178, 194, 255 },
        { 80,  200, 160, 255 },
        { 255, 255, 255, 40 },
    },
    /* HUD_THEME_LIGHT */
    {
        { 250, 251, 253, 170 },
        { 0,   0,   0,   45 },
        { 18,  22,  30,  255 },
        { 78,  86,  102, 255 },
        { 18,  150, 110, 255 },
        { 0,   0,   0,   38 },
    },
};

/*
 * Turn the user's choices (HudStyle) into the actual colors.
 *
 * Dark/Light use the presets above. Custom uses your background color
 * and borrows text/border colors from whichever preset is readable on
 * it: dark text on bright backgrounds, light text on dark ones.
 * The accent color and opacity are applied on top in every case.
 */
Theme build_theme(const HudStyle *style)
{
    Theme theme;

    if (style->theme == HUD_THEME_CUSTOM) {
        BYTE r = GetRValue(style->background);
        BYTE g = GetGValue(style->background);
        BYTE b = GetBValue(style->background);

        /* Perceived brightness (0..255): green looks brightest, blue darkest. */
        double brightness = 0.299 * r + 0.587 * g + 0.114 * b;

        /*
         * At low opacity you mostly see the (blurred) wallpaper through
         * the color. Assume a fairly dark wallpaper for that part, so a
         * faint bright tint doesn't get dark, unreadable text.
         */
        double opacity = style->opacity / 100.0;
        brightness = brightness * opacity + 60.0 * (1.0 - opacity);

        theme = THEMES[brightness > 150 ? HUD_THEME_LIGHT : HUD_THEME_DARK];
        theme.panel.r = r;
        theme.panel.g = g;
        theme.panel.b = b;
    } else if (style->theme == HUD_THEME_LIGHT) {
        theme = THEMES[HUD_THEME_LIGHT];
    } else {
        theme = THEMES[HUD_THEME_DARK];
    }

    int opacity = style->opacity;
    if (opacity < 0)   opacity = 0;
    if (opacity > 100) opacity = 100;
    theme.panel.a = (BYTE)(opacity * 255 / 100);

    theme.accent.r = GetRValue(style->accent);
    theme.accent.g = GetGValue(style->accent);
    theme.accent.b = GetBValue(style->accent);
    theme.accent.a = 255;

    return theme;
}

/* ------------------------------------------------------------------ */
/* Canvas: our own pixel buffer                                        */
/* ------------------------------------------------------------------ */

/* How much bigger text is drawn before being shrunk (4 = 4x4 blocks). */
#define TEXT_SUPERSAMPLE 4

HBITMAP create_image(HDC reference, int width, int height, DWORD **pixels);

/* Paint `color` onto one pixel, `coverage` (0..1) of the way. */
void blend_pixel(DWORD *dst, Color color, double coverage)
{
    double a = (color.a / 255.0) * coverage;
    if (a <= 0.0) {
        return;
    }
    if (a > 1.0) {
        a = 1.0;
    }

    double keep = 1.0 - a;
    DWORD d = *dst;

    int out_a = (int)(255.0 * a + ((d >> 24) & 0xFF) * keep + 0.5);
    int out_r = (int)(color.r * a + ((d >> 16) & 0xFF) * keep + 0.5);
    int out_g = (int)(color.g * a + ((d >> 8) & 0xFF) * keep + 0.5);
    int out_b = (int)(color.b * a + (d & 0xFF) * keep + 0.5);

    *dst = ((DWORD)out_a << 24) | ((DWORD)out_r << 16) |
           ((DWORD)out_g << 8) | (DWORD)out_b;
}

/*
 * Distance from point (px, py) to the edge of a rounded rectangle.
 * Negative = inside, positive = outside. Used for smooth edges.
 */
double rounded_rect_distance(
    double px, double py,
    double x, double y, double w, double h, double radius)
{
    double qx = fabs(px - (x + w / 2)) - (w / 2 - radius);
    double qy = fabs(py - (y + h / 2)) - (h / 2 - radius);

    double ox = qx > 0 ? qx : 0;
    double oy = qy > 0 ? qy : 0;
    double inside = qx > qy ? qx : qy;
    if (inside > 0) {
        inside = 0;
    }

    return sqrt(ox * ox + oy * oy) + inside - radius;
}

/* Turn a distance into "how much of this pixel is covered" (0..1). */
double coverage(double distance)
{
    double c = 0.5 - distance;
    return c < 0 ? 0 : (c > 1 ? 1 : c);
}

/*
 * The whole-window background: a rounded rectangle filled with `panel`,
 * plus a 1 px `border` along its edge. The canvas must start cleared.
 *
 * Speed trick: the smooth-edge math (a square root per pixel) only
 * matters near the edges. Everything further inside than the corner
 * radius (+ a little for the border and smoothing) is the exact same
 * color, so we compute that color once and copy it. That's ~90% of the
 * pixels done with a plain copy instead of the math.
 */
void fill_panel(Canvas *canvas, double radius, Color panel, Color border)
{
    int w = canvas->width;
    int h = canvas->height;
    int band = (int)radius + 3;            /* edge zone that needs the math */

    DWORD inside = 0;                       /* the interior color, once */
    blend_pixel(&inside, panel, 1.0);

    for (int py = 0; py < h; py++) {
        DWORD *row = &canvas->pixels[py * w];
        BOOL edge_row = (py < band || py >= h - band);

        for (int px = 0; px < w; px++) {
            if (!edge_row && px == band) {
                /* Jump over the flat middle of this row. */
                int end = w - band;
                for (int i = px; i < end; i++) row[i] = inside;
                px = end - 1;
                continue;
            }

            double d = rounded_rect_distance(px + 0.5, py + 0.5,
                                             0, 0, w, h, radius);
            double outer = coverage(d);          /* inside the shape */
            if (outer > 0) {
                double inner = coverage(d + 1.0); /* minus the 1 px edge */
                blend_pixel(&row[px], panel, outer);
                blend_pixel(&row[px], border, outer - inner);
            }
        }
    }
}

/* Fill a rounded rectangle with smooth edges. */
void fill_rounded_rect(
    Canvas *canvas, int x, int y, int w, int h, double radius, Color color)
{
    if (w <= 0 || h <= 0) {
        return;
    }

    for (int py = y; py < y + h; py++) {
        if (py < 0 || py >= canvas->height) continue;

        for (int px = x; px < x + w; px++) {
            if (px < 0 || px >= canvas->width) continue;

            double d = rounded_rect_distance(px + 0.5, py + 0.5,
                                             x, y, w, h, radius);
            double c = coverage(d);
            if (c > 0) {
                blend_pixel(&canvas->pixels[py * canvas->width + px], color, c);
            }
        }
    }
}

/* Background panel + 1 px border, both following the rounded shape. */
static void draw_panel(Canvas *canvas, const Theme *theme, BOOL glass)
{
    Color panel = theme->panel;
    if (!glass) {
        panel.a = 255;   // no blur available: solid background
    }

    fill_panel(canvas, HUD_CORNER_SIZE / 2.0, panel, theme->border);
}

/* A progress bar: empty track, then the filled part on top. */
static void draw_bar(
    Canvas *canvas, const Theme *theme,
    int x, int y, int width, int height, double percent)
{
    double radius = height / 2.0;

    fill_rounded_rect(canvas, x, y, width, height, radius, theme->track);

    int fill = (int)(width * percent / 100.0 + 0.5);
    if (fill < 0) fill = 0;
    if (fill > width) fill = width;

    /* Keep tiny values visible as a small round dot. */
    if (percent > 0.0 && fill < height) {
        fill = height;
    }

    fill_rounded_rect(canvas, x, y, fill, height, radius, theme->accent);
}

/* Draw one line of text, vertically centered (align: DT_LEFT/CENTER/RIGHT). */
void draw_text_aligned(
    Canvas *canvas,
    const wchar_t *text,
    int x, int y, int width, int height,
    Color color, int font_size, BOOL bold, UINT align)
{
    /* Never draw text smaller than this, even when the HUD is shrunk. */
    if (font_size < 8) {
        font_size = 8;
    }

    RECT box = { x, y, x + width, y + height };

    /* Clip the box to the canvas. */
    if (box.left < 0) box.left = 0;
    if (box.top < 0) box.top = 0;
    if (box.right > canvas->width) box.right = canvas->width;
    if (box.bottom > canvas->height) box.bottom = canvas->height;
    if (box.left >= box.right || box.top >= box.bottom) {
        return;
    }

    const int ss = TEXT_SUPERSAMPLE;
    int box_w = box.right - box.left;
    int box_h = box.bottom - box.top;

    /* 1. A black mask image, `ss` times bigger than the text box. */
    DWORD *mask = NULL;
    HBITMAP mask_image = create_image(canvas->reference, box_w * ss, box_h * ss, &mask);
    if (!mask_image) {
        return;
    }
    HDC mask_dc = CreateCompatibleDC(canvas->reference);
    HGDIOBJ old_image = SelectObject(mask_dc, mask_image);
    ZeroMemory(mask, (size_t)box_w * ss * box_h * ss * sizeof(DWORD));

    /* 2. Draw the text in white, `ss` times bigger. At that size GDI
     *    always smooths the edges (gray level = coverage). */
    HFONT font = CreateFontW(
        -font_size * ss, 0, 0, 0,
        bold ? FW_BOLD : FW_NORMAL,
        FALSE, FALSE, FALSE,
        DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS,
        ANTIALIASED_QUALITY,
        DEFAULT_PITCH | FF_DONTCARE,
        L"Segoe UI"
    );
    HGDIOBJ old_font = SelectObject(mask_dc, font);

    SetTextColor(mask_dc, RGB(255, 255, 255));
    SetBkMode(mask_dc, TRANSPARENT);

    /* The full (unclipped) text box, in big-mask coordinates. */
    RECT text_box = {
        (x - box.left) * ss,
        (y - box.top) * ss,
        (x - box.left + width) * ss,
        (y - box.top + height) * ss
    };
    DrawTextW(mask_dc, text, -1, &text_box,
              align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

    SelectObject(mask_dc, old_font);
    DeleteObject(font);
    GdiFlush();   // make sure GDI has finished writing the mask pixels

    /*
     * 3. Shrink: each canvas pixel = average of an ss x ss block of the
     *    mask. That average is how much of the pixel the text covers.
     *    Paint the real text color onto the canvas with that coverage.
     */
    int mask_w = box_w * ss;
    double block = (double)ss * ss * 255.0;

    for (int py = 0; py < box_h; py++) {
        for (int px = 0; px < box_w; px++) {
            unsigned sum = 0;
            for (int sy = 0; sy < ss; sy++) {
                const DWORD *row = &mask[(py * ss + sy) * mask_w + px * ss];
                for (int sx = 0; sx < ss; sx++) {
                    sum += (row[sx] >> 8) & 0xFF;   // green channel
                }
            }
            if (sum > 0) {
                int i = (box.top + py) * canvas->width + (box.left + px);
                blend_pixel(&canvas->pixels[i], color, sum / block);
            }
        }
    }

    SelectObject(mask_dc, old_image);
    DeleteDC(mask_dc);
    DeleteObject(mask_image);
}

/* Left-aligned text (what the HUD uses everywhere). */
static void draw_text(
    Canvas *canvas, const wchar_t *text,
    int x, int y, int width, int height,
    Color color, int font_size, BOOL bold)
{
    draw_text_aligned(canvas, text, x, y, width, height,
                      color, font_size, bold, DT_LEFT);
}

/* ------------------------------------------------------------------ */
/* The HUD                                                             */
/* ------------------------------------------------------------------ */

/* Create a 32-bit image we can access pixel by pixel. */
HBITMAP create_image(HDC reference, int width, int height, DWORD **pixels)
{
    BITMAPINFO info;
    ZeroMemory(&info, sizeof(info));
    info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    info.bmiHeader.biWidth = width;
    info.bmiHeader.biHeight = -height;   // negative = rows go top to bottom
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;

    void *bits = NULL;
    HBITMAP image = CreateDIBSection(reference, &info, DIB_RGB_COLORS,
                                     &bits, NULL, 0);
    *pixels = (DWORD *)bits;
    return image;
}

/*
 * LAYOUT (in "design pixels" for a 340 px wide HUD; scaled to the real
 * width). Rows stack from the top, so the HUD's height depends on which
 * stats are turned on:
 *
 *   MEZZANINE                               <- header
 *   SYSTEM PERFORMANCE
 *   CPU                              3.5%   <- "bar row": label, value, bar
 *   ===========-----------------------
 *   RAM                     13.4 / 23.7 GB
 *   GPU              2%  ·  62°C  ·  1.2 / 8 GB
 *   NET                ↓ 9.60 Mbps  ↑ 0.27 Mbps   <- "text row" (no bar)
 *   C:      234 / 258 GB    D:     28 / 217 GB  <- disks, two per row
 *   DRAG TO MOVE  •  RIGHT-CLICK FOR MENU   <- footer ("LOCKED IN PLACE" when locked)
 */
#define LAYOUT_HEADER   68
#define LAYOUT_BAR_ROW  54
#define LAYOUT_TEXT_ROW 36
#define LAYOUT_FOOTER   40

static BOOL gpu_row_visible(const HudData *data)
{
    return data->show_gpu && data->gpu.available;
}

static int disk_rows(const HudData *data)
{
    return data->show_disk ? (data->disk.count + 1) / 2 : 0;
}

int hud_base_height(const HudData *data)
{
    int height = LAYOUT_HEADER + 2 * LAYOUT_BAR_ROW + LAYOUT_FOOTER;
    if (gpu_row_visible(data)) height += LAYOUT_BAR_ROW;
    if (data->show_network)    height += LAYOUT_TEXT_ROW;
    height += disk_rows(data) * LAYOUT_BAR_ROW;
    return height;
}

/*
 * Speed in megabits per second, like internet plans and speed tests:
 * "0.04 Mbps", "4.25 Mbps", "38.6 Mbps", "312 Mbps".
 * (1 byte = 8 bits, 1 megabit = 1,000,000 bits.)
 */
static void format_speed(wchar_t *out, size_t count, double bytes_per_s)
{
    double mbps = bytes_per_s * 8.0 / 1000000.0;
    const wchar_t *format = mbps < 10.0  ? L"%.2f Mbps"
                          : mbps < 100.0 ? L"%.1f Mbps"
                          :                L"%.0f Mbps";
    _snwprintf(out, count - 1, format, mbps);
    out[count - 1] = L'\0';
}

static void draw_contents(
    Canvas *canvas, const Theme *theme, const HudData *data)
{
    int width = canvas->width;
    int height = canvas->height;

    /*
     * Everything scales with the width. (The window keeps its height in
     * proportion, but if it's ever shorter, shrink to fit so nothing is
     * cut off.)
     */
    double scale = (double)width / HUD_BASE_WIDTH;
    double fit = (double)height / hud_base_height(data);
    if (fit < scale) scale = fit;

    #define S(value) ((int)((value) * scale + 0.5))

    int margin = S(20);
    int content_width = width - 2 * margin;
    int bar_height = S(6) < 4 ? 4 : S(6);
    wchar_t value[128];

    draw_text(canvas, L"MEZZANINE",
              margin, S(12), content_width, S(28),
              theme->text, S(17), TRUE);
    draw_text(canvas, L"SYSTEM PERFORMANCE",
              margin, S(39), content_width, S(20),
              theme->muted, S(10), FALSE);

    int y = LAYOUT_HEADER;   /* in design pixels */

    /* One "label ...... value" line with a bar under it. */
    #define BAR_ROW(x, w, label, percent)                                     \
        do {                                                                  \
            draw_text(canvas, (label), (x), S(y), (w), S(24),                 \
                      theme->text, S(14), TRUE);                              \
            draw_text_aligned(canvas, value, (x), S(y), (w), S(24),           \
                              theme->text, S(13), FALSE, DT_RIGHT);           \
            draw_bar(canvas, theme, (x), S(y + 31), (w), bar_height,          \
                     (percent));                                              \
        } while (0)

    FORMAT_TEXT(value, L"%.1f%%", data->cpu_usage);
    BAR_ROW(margin, content_width, L"CPU", data->cpu_usage);
    y += LAYOUT_BAR_ROW;

    FORMAT_TEXT(value, L"%.1f / %.1f GB",
                data->memory.used_mb / 1024.0, data->memory.total_mb / 1024.0);
    BAR_ROW(margin, content_width, L"RAM", data->memory.usage_percent);
    y += LAYOUT_BAR_ROW;

    if (gpu_row_visible(data)) {
        const GpuInfo *g = &data->gpu;
        FORMAT_TEXT(value, L"%.0f%%  \x00B7  %d\x00B0" L"C  \x00B7  %.1f / %.0f GB",
                    g->usage_percent, g->temperature_c,
                    g->vram_used_mb / 1024.0, g->vram_total_mb / 1024.0);
        BAR_ROW(margin, content_width, L"GPU", g->usage_percent);
        y += LAYOUT_BAR_ROW;
    }

    if (data->show_network) {
        if (data->network.available) {
            wchar_t down[32], up[32];
            format_speed(down, 32, data->network.down_bytes_per_s);
            format_speed(up, 32, data->network.up_bytes_per_s);
            FORMAT_TEXT(value, L"\x2193 %ls     \x2191 %ls", down, up);
        } else {
            FORMAT_TEXT(value, L"\x2193 --     \x2191 --");
        }
        draw_text(canvas, L"NET", margin, S(y), content_width, S(24),
                  theme->text, S(14), TRUE);
        draw_text_aligned(canvas, value, margin, S(y), content_width, S(24),
                          theme->text, S(13), FALSE, DT_RIGHT);
        y += LAYOUT_TEXT_ROW;
    }

    /* Disks, two side by side per row. */
    if (data->show_disk) {
        int gap = S(18);
        int half = (content_width - gap) / 2;

        for (int i = 0; i < data->disk.count; i++) {
            int column = i % 2;
            int x = margin + column * (half + gap);
            wchar_t label[8];
            FORMAT_TEXT(label, L"%lc:", data->disk.drives[i].letter);
            FORMAT_TEXT(value, L"%.0f / %.0f GB",
                        data->disk.drives[i].used_gb, data->disk.drives[i].total_gb);
            BAR_ROW(x, half, label, data->disk.drives[i].usage_percent);
            if (column == 1 || i == data->disk.count - 1) {
                y += LAYOUT_BAR_ROW;
            }
        }
    }

    #undef BAR_ROW

    /* Footer stays pinned to the bottom edge. */
    draw_text(canvas, data->position_locked
                      ? L"LOCKED IN PLACE  \x2022  RIGHT-CLICK FOR MENU"
                      : L"DRAG TO MOVE  \x2022  RIGHT-CLICK FOR MENU",
              margin, height - S(29), content_width, S(18),
              theme->muted, S(9), FALSE);

    #undef S
}

void render_hud(
    HDC hdc,
    const RECT *rect,
    const HudData *data,
    const HudStyle *style,
    BOOL glass)
{
    int width = rect->right - rect->left;
    int height = rect->bottom - rect->top;
    if (width <= 0 || height <= 0) {
        return;
    }

    Theme colors = build_theme(style);
    const Theme *theme = &colors;

    /* Set up the canvas (text masks are made per text, in draw_text). */
    Canvas canvas;
    canvas.width = width;
    canvas.height = height;
    canvas.reference = hdc;

    HBITMAP canvas_image = create_image(hdc, width, height, &canvas.pixels);
    if (!canvas_image) {
        return;
    }

    HDC canvas_dc = CreateCompatibleDC(hdc);
    HGDIOBJ old_canvas = SelectObject(canvas_dc, canvas_image);

    /* Start fully transparent, then draw everything. */
    ZeroMemory(canvas.pixels, (size_t)width * height * sizeof(DWORD));

    draw_panel(&canvas, theme, glass);
    draw_contents(&canvas, theme, data);

    /* Copy the finished image (including transparency) to the window. */
    BitBlt(hdc, 0, 0, width, height, canvas_dc, 0, 0, SRCCOPY);

    SelectObject(canvas_dc, old_canvas);
    DeleteDC(canvas_dc);
    DeleteObject(canvas_image);
}
