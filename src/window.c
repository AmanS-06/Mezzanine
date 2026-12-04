#include <windows.h>

#include "window.h"
#include "desktop.h"
#include "render.h"
#include "cpu.h"
#include "memory.h"
#include "tray.h"
#include "resource.h"
#include "config.h"
#include "glass.h"
#include "appearance.h"
#include "gpu.h"
#include "network.h"
#include "disk.h"

/*
 * Starting width = the width the layout was designed for (render.h).
 * The height always follows the width (see height_for_width), so the
 * layout keeps its proportions at any size.
 */
#define HUD_WIDTH  HUD_BASE_WIDTH

/* Width limits (minimum = 70% of the design size, so text stays readable). */
#define HUD_MIN_WIDTH  238
#define HUD_MAX_WIDTH  1200

/* Disk space barely changes: refresh it every this many seconds. */
#define DISK_REFRESH_TICKS 15

/* How close to an edge (in pixels) the cursor must be to resize. */
#define RESIZE_GRIP 8

/*
 * Gap (in pixels) between the HUD and the taskbar side / top of the
 * screen when it opens. 0 = touching. Applies at any HUD size, because
 * the position is calculated from the HUD's right edge.
 */
#define HUD_MARGIN_RIGHT 0
#define HUD_MARGIN_TOP   0

/* Menu item IDs (same menu for right-clicking the HUD or the tray icon). */
#define MENU_TOPMOST     1001
#define MENU_EXIT        1002
#define MENU_SHOW_HIDE   1003
#define MENU_LOCK_SIZE   1004
#define MENU_APPEARANCE  1005   // opens the Appearance panel
#define MENU_SHOW_GPU    1006   // "Show" submenu: which stats are on
#define MENU_SHOW_NET    1007
#define MENU_SHOW_DISK   1008
#define MENU_LOCK_POS    1009   // stop it from being dragged around
#define MENU_CORNER_TR   1010   // "Lock to corner" submenu: move to that
#define MENU_CORNER_TL   1011   // corner of the screen and stay locked there
#define MENU_CORNER_BR   1012
#define MENU_CORNER_BL   1013

/* Glass state, decided when the window is created. */
static BOOL glass_enabled = FALSE;       // blur behind the HUD works
static BOOL system_corners = FALSE;      // Windows 11 rounds our corners

/*
 * Remembered settings (size, lock, always-on-top). Loaded at startup,
 * saved whenever one of them changes. size_locked = TRUE means the edges
 * can't be dragged to resize; position_locked = TRUE means it can't be
 * dragged around.
 */
static HudSettings settings = {
    HUD_WIDTH, 0,            // size (height is calculated from the width)
    FALSE,                   // size_locked
    FALSE, 0, 0,             // has_position, x, y (none yet: top-right)
    FALSE,                   // position_locked
    HUD_CORNER_NONE,         // corner (locked to a screen corner?)
    FALSE,                   // always_on_top
    {                        // colors
        HUD_THEME_DARK,
        HUD_DEFAULT_BACKGROUND,
        HUD_DEFAULT_ACCENT,
        HUD_DEFAULT_OPACITY
    },
    FALSE,                   // show_gpu: off by default, it can stop a
                             // laptop's NVIDIA GPU from sleeping (README)
    TRUE,                    // show_network
    TRUE                     // show_disk
};

/* Forward declaration: the HUD window (set in window_create). */
static HWND hud_window;

/*
 * Called by the Appearance panel after every change: redraw the HUD in
 * the new colors, and write the settings file when the change is final.
 */
static void on_appearance_change(BOOL save)
{
    if (save) {
        config_save(&settings);
    }
    if (hud_window) {
        InvalidateRect(hud_window, NULL, FALSE);
    }
}

/* App icon: large for the .exe/Alt+Tab, small for the tray. */
static HICON icon_large = NULL;
static HICON icon_small = NULL;

/*
 * Explorer broadcasts this message when it (re)starts. Tray icons are
 * lost when Explorer crashes/restarts, so we add ours again.
 */
static UINT taskbar_created_msg = 0;

/* Latest readings, updated by the timer and drawn by WM_PAINT. */
static HudData data;
static int disk_ticks = 0;

/* TRUE while the HUD is being moved/resized with the mouse. */
static BOOL in_size_move = FALSE;

/* While resizing: which sides stay put (decided when the resize starts). */
static BOOL resize_anchor_right = FALSE;
static BOOL resize_anchor_bottom = FALSE;

/* TRUE if a redraw was skipped because the HUD was covered. */
static BOOL display_stale = FALSE;

/*
 * Read all stats. Optional ones are only read when shown (e.g. turning
 * GPU off means the NVIDIA driver isn't asked at all).
 */
static void collect_data(BOOL refresh_disk)
{
    data.cpu_usage = cpu_get_usage();
    data.memory = memory_get_info();

    data.show_gpu = settings.show_gpu;
    if (settings.show_gpu) {
        data.gpu = gpu_get_info();
    }

    data.show_network = settings.show_network;
    if (settings.show_network) {
        data.network = network_get_info();
    }

    data.position_locked = settings.position_locked;

    data.show_disk = settings.show_disk;
    if (settings.show_disk &&(refresh_disk || ++disk_ticks >= DISK_REFRESH_TICKS)) {
        data.disk = disk_get_info();
        disk_ticks = 0;
    }
}

/* The height that keeps the layout in proportion at this width. */
static int height_for_width(int width)
{
    return (int)((double)hud_base_height(&data) * width / HUD_BASE_WIDTH + 0.5);
}

/* Widest the HUD may get: within the limit AND short enough to fit the screen. */
static int max_width(void)
{
    RECT work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

    int by_screen_w = work.right - work.left;
    int by_screen_h = (int)((double)(work.bottom - work.top) * HUD_BASE_WIDTH /
                            hud_base_height(&data));
    int w = HUD_MAX_WIDTH;
    if (w > by_screen_w) w = by_screen_w;
    if (w > by_screen_h) w = by_screen_h;
    return w < HUD_MIN_WIDTH ? HUD_MIN_WIDTH : w;
}

static void get_anchors(HWND hwnd, BOOL *right, BOOL *bottom);

/*
 * Make the window height match its content (after a stat is turned on or
 * off, or e.g. the GPU becomes readable). The top edge stays in place,
 * or the bottom edge if the HUD sits at the bottom of the screen.
 */
static void fit_height(HWND hwnd)
{
    RECT rc;
    GetWindowRect(hwnd, &rc);
    int width = rc.right - rc.left;
    int height = height_for_width(width);

    if (height != rc.bottom - rc.top) {
        BOOL right, bottom;
        get_anchors(hwnd, &right, &bottom);
        int top = bottom ? rc.bottom - height : rc.top;
        SetWindowPos(hwnd, NULL, rc.left, top, width, height,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        settings.height = height;
        settings.y = top;
    }
}

/* A hook that tells us when the active window changes (hud_window is above). */
static HWINEVENTHOOK foreground_hook = NULL;

/*
 * Called by Windows whenever the foreground (active) window changes,
 * e.g. when you press Win+D. Lets the HUD fix its layer instantly
 * instead of waiting for the next timer tick.
 */
static void CALLBACK on_foreground_change(
    HWINEVENTHOOK hook, DWORD event, HWND window,
    LONG object_id, LONG child_id, DWORD thread_id, DWORD time
)
{
    (void)hook; (void)event; (void)window;
    (void)object_id; (void)child_id; (void)thread_id; (void)time;

    if (hud_window && IsWindowVisible(hud_window)) {
        desktop_update_layer(hud_window);
    }
}

/*
 * Tell Windows what part of the HUD the cursor is over.
 * Edges/corners -> resize (Windows shows the resize cursor and handles
 * the dragging for us). Everywhere else -> "title bar", which moves it.
 */
static LRESULT edge_hit_test(HWND hwnd, LPARAM lParam);

/* Work area (screen minus taskbar) of the monitor the HUD is on. */
static RECT work_area_of(HWND hwnd)
{
    MONITORINFO info;
    info.cbSize = sizeof(info);
    GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &info);
    return info.rcWork;
}

/*
 * Which corner stays still when the HUD changes size: the corner it's
 * locked to, otherwise whichever screen edges it touches (right / bottom),
 * otherwise the top-left one.
 */
static void get_anchors(HWND hwnd, BOOL *right, BOOL *bottom)
{
    if (settings.position_locked && settings.corner != HUD_CORNER_NONE) {
        *right  = settings.corner == HUD_CORNER_TOP_RIGHT ||
                  settings.corner == HUD_CORNER_BOTTOM_RIGHT;
        *bottom = settings.corner == HUD_CORNER_BOTTOM_RIGHT ||
                  settings.corner == HUD_CORNER_BOTTOM_LEFT;
        return;
    }
    RECT rc, work = work_area_of(hwnd);
    GetWindowRect(hwnd, &rc);
    *right  = rc.right >= work.right;
    *bottom = rc.bottom >= work.bottom;
}

/* Where the HUD goes in `corner` of `work`, at this size. */
static POINT corner_position(int corner, RECT work, int width, int height)
{
    POINT p;
    BOOL right  = corner == HUD_CORNER_TOP_RIGHT || corner == HUD_CORNER_BOTTOM_RIGHT;
    BOOL bottom = corner == HUD_CORNER_BOTTOM_RIGHT || corner == HUD_CORNER_BOTTOM_LEFT;
    p.x = right  ? work.right - width - HUD_MARGIN_RIGHT : work.left;
    p.y = bottom ? work.bottom - height : work.top + HUD_MARGIN_TOP;
    return p;
}

static LRESULT hit_test(HWND hwnd, LPARAM lParam)
{
    /* Locked in place: no moving (HTCLIENT = just a normal click). */
    LRESULT body = settings.position_locked ? HTCLIENT : HTCAPTION;

    if (settings.size_locked) {
        return body;
    }

    LRESULT hit = edge_hit_test(hwnd, lParam);
    if (hit == HTCAPTION) {
        return body;
    }

    /*
     * Locked in place: only the edges away from the anchored corner, so
     * that corner stays exactly where it is.
     */
    if (settings.position_locked) {
        BOOL right, bottom;
        get_anchors(hwnd, &right, &bottom);
        LRESULT side   = right  ? HTLEFT : HTRIGHT;
        LRESULT end    = bottom ? HTTOP  : HTBOTTOM;
        LRESULT corner = right ? (bottom ? HTTOPLEFT  : HTBOTTOMLEFT)
                               : (bottom ? HTTOPRIGHT : HTBOTTOMRIGHT);
        return (hit == side || hit == end || hit == corner) ? hit : HTCLIENT;
    }
    return hit;
}

/* Which edge/corner the cursor is on (HTCAPTION = none). */
static LRESULT edge_hit_test(HWND hwnd, LPARAM lParam)
{
    POINT p = { (short)LOWORD(lParam), (short)HIWORD(lParam) };
    ScreenToClient(hwnd, &p);

    RECT rc;
    GetClientRect(hwnd, &rc);

    BOOL left   = p.x < RESIZE_GRIP;
    BOOL right  = p.x >= rc.right - RESIZE_GRIP;
    BOOL top    = p.y < RESIZE_GRIP;
    BOOL bottom = p.y >= rc.bottom - RESIZE_GRIP;

    /*
     * The corners are rounded off, so give them a bigger grab area:
     * anywhere along an edge within one corner-size of a corner counts.
     */
    int c = HUD_CORNER_SIZE;
    BOOL near_left   = p.x < c;
    BOOL near_right  = p.x >= rc.right - c;
    BOOL near_top    = p.y < c;
    BOOL near_bottom = p.y >= rc.bottom - c;

    if ((top && near_left)     || (left && near_top))     return HTTOPLEFT;
    if ((top && near_right)    || (right && near_top))    return HTTOPRIGHT;
    if ((bottom && near_left)  || (left && near_bottom))  return HTBOTTOMLEFT;
    if ((bottom && near_right) || (right && near_bottom)) return HTBOTTOMRIGHT;
    if (left)   return HTLEFT;
    if (right)  return HTRIGHT;
    if (top)    return HTTOP;
    if (bottom) return HTBOTTOM;

    return HTCAPTION;
}

/* Re-cut the rounded window shape to match the current size. */
static void update_shape(HWND hwnd, int width, int height)
{
    HRGN shape = CreateRoundRectRgn(
        0, 0, width + 1, height + 1,
        HUD_CORNER_SIZE, HUD_CORNER_SIZE
    );
    SetWindowRgn(hwnd, shape, TRUE);   // Windows owns the region now
}

/* Copy the HUD's current spot into the settings (saved by the caller). */
static void remember_position(HWND hwnd)
{
    RECT rc;
    GetWindowRect(hwnd, &rc);
    settings.x = rc.left;
    settings.y = rc.top;
    settings.has_position = TRUE;
}

/* Move the HUD into the corner it's locked to (on the screen it's on). */
static void snap_to_corner(HWND hwnd)
{
    if (!settings.position_locked || settings.corner == HUD_CORNER_NONE) {
        return;
    }
    RECT rc;
    GetWindowRect(hwnd, &rc);
    POINT p = corner_position(settings.corner, work_area_of(hwnd),
                              rc.right - rc.left, rc.bottom - rc.top);
    if (p.x != rc.left || p.y != rc.top) {
        SetWindowPos(hwnd, NULL, p.x, p.y, 0, 0,
                     SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    remember_position(hwnd);
}

/* Hide the HUD to the tray, or bring it back. */
static void set_hud_visible(HWND hwnd, BOOL visible)
{
    if (visible) {
        ShowWindow(hwnd, SW_SHOWNOACTIVATE);
        desktop_set_topmost(hwnd, desktop_is_topmost());   // re-apply layer
    } else {
        ShowWindow(hwnd, SW_HIDE);
    }
}

static void run_menu_command(HWND hwnd, int choice);

static void show_context_menu(HWND hwnd)
{
    HMENU menu = CreatePopupMenu();
    if (!menu) {
        return;
    }

    BOOL visible = IsWindowVisible(hwnd);

    AppendMenuW(
        menu,
        MF_STRING,
        MENU_SHOW_HIDE,
        visible ? L"Hide to tray" : L"Show HUD"
    );
    AppendMenuW(
        menu,
        MF_STRING | (desktop_is_topmost() ? MF_CHECKED : MF_UNCHECKED),
        MENU_TOPMOST,
        L"Always on top"
    );
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(
        menu,
        MF_STRING | (settings.position_locked ? MF_CHECKED : MF_UNCHECKED),
        MENU_LOCK_POS,
        L"Lock position"
    );
    AppendMenuW(
        menu,
        MF_STRING | (settings.size_locked ? MF_CHECKED : MF_UNCHECKED),
        MENU_LOCK_SIZE,
        L"Lock size"
    );
    // "Lock to corner" submenu: snap into a screen corner and stay there.
    HMENU corner_menu = CreatePopupMenu();
    if (corner_menu) {
        static const struct { int corner; UINT id; const wchar_t *name; } CORNERS[] = {
            { HUD_CORNER_TOP_RIGHT,    MENU_CORNER_TR, L"Top right" },
            { HUD_CORNER_TOP_LEFT,     MENU_CORNER_TL, L"Top left" },
            { HUD_CORNER_BOTTOM_RIGHT, MENU_CORNER_BR, L"Bottom right" },
            { HUD_CORNER_BOTTOM_LEFT,  MENU_CORNER_BL, L"Bottom left" },
        };
        for (int i = 0; i < 4; i++) {
            BOOL here = settings.position_locked && settings.corner == CORNERS[i].corner;
            AppendMenuW(corner_menu, MF_STRING | (here ? MF_CHECKED : 0),
                        CORNERS[i].id, CORNERS[i].name);
        }
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)corner_menu, L"Lock to corner");
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, MENU_APPEARANCE, L"Appearance...");

    // "Show" submenu: turn the extra stats on/off.
    HMENU show_menu = CreatePopupMenu();
    if (show_menu) {
        AppendMenuW(show_menu, MF_STRING | (settings.show_gpu ? MF_CHECKED : 0),
                    MENU_SHOW_GPU, L"GPU");
        AppendMenuW(show_menu, MF_STRING | (settings.show_network ? MF_CHECKED : 0),
                    MENU_SHOW_NET, L"Network speed");
        AppendMenuW(show_menu, MF_STRING | (settings.show_disk ? MF_CHECKED : 0),
                    MENU_SHOW_DISK, L"Disk space");
        AppendMenuW(menu, MF_POPUP, (UINT_PTR)show_menu, L"Show");
    }

    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING, MENU_EXIT, L"Exit");

    POINT cursor;
    GetCursorPos(&cursor);

    /* Required so the menu closes when you click somewhere else. */
    SetForegroundWindow(hwnd);

    int choice = TrackPopupMenu(
        menu,
        TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY,
        cursor.x, cursor.y,
        0, hwnd, NULL
    );

    PostMessageW(hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);

    run_menu_command(hwnd, choice);
}

/* Carry out a menu choice (from the menu, or sent as WM_COMMAND). */
static void run_menu_command(HWND hwnd, int choice)
{
    if (choice == MENU_SHOW_HIDE) {
        set_hud_visible(hwnd, !IsWindowVisible(hwnd));
    } else if (choice == MENU_APPEARANCE) {
        appearance_open((HINSTANCE)GetWindowLongPtrW(hwnd, GWLP_HINSTANCE),
                        hwnd, &settings.style, on_appearance_change);
    } else if (choice == MENU_SHOW_GPU || choice == MENU_SHOW_NET ||
               choice == MENU_SHOW_DISK) {
        if (choice == MENU_SHOW_GPU) {
            settings.show_gpu = !settings.show_gpu;
            if (!settings.show_gpu) {
                gpu_shutdown();             // stop talking to the driver
            }
        } else if (choice == MENU_SHOW_NET) {
            settings.show_network = !settings.show_network;
        } else {
            settings.show_disk = !settings.show_disk;
        }
        collect_data(TRUE);
        fit_height(hwnd);                   // grow/shrink to fit the rows
        config_save(&settings);
        InvalidateRect(hwnd, NULL, FALSE);
    } else if (choice == MENU_LOCK_SIZE) {
        settings.size_locked = !settings.size_locked;
        config_save(&settings);
    } else if (choice == MENU_LOCK_POS) {
        settings.position_locked = !settings.position_locked;
        settings.corner = HUD_CORNER_NONE;   // locked (or freed) right here
        remember_position(hwnd);
        config_save(&settings);
        data.position_locked = settings.position_locked;
        InvalidateRect(hwnd, NULL, FALSE);   // footer text changes
    } else if (choice >= MENU_CORNER_TR && choice <= MENU_CORNER_BL) {
        // Snap to that corner of this screen and lock it there.
        static const int CORNER_FOR_MENU[] = {
            HUD_CORNER_TOP_RIGHT, HUD_CORNER_TOP_LEFT,
            HUD_CORNER_BOTTOM_RIGHT, HUD_CORNER_BOTTOM_LEFT
        };
        settings.corner = CORNER_FOR_MENU[choice - MENU_CORNER_TR];
        settings.position_locked = TRUE;
        snap_to_corner(hwnd);
        config_save(&settings);
        data.position_locked = TRUE;
        InvalidateRect(hwnd, NULL, FALSE);
    } else if (choice == MENU_TOPMOST) {
        desktop_set_topmost(hwnd, !desktop_is_topmost());
        settings.always_on_top = desktop_is_topmost();
        config_save(&settings);
    } else if (choice == MENU_EXIT) {
        DestroyWindow(hwnd);
    }
}

static void paint(HWND hwnd)
{
    PAINTSTRUCT ps;
    HDC hdc = BeginPaint(hwnd, &ps);

    RECT rect;
    GetClientRect(hwnd, &rect);

    /*
     * render_hud draws into its own off-screen image and copies it to
     * the window in one go (no flicker), including per-pixel
     * transparency for the glass effect.
     */
    render_hud(hdc, &rect, &data, &settings.style, glass_enabled);

    EndPaint(hwnd, &ps);
}

static LRESULT CALLBACK WndProc(
    HWND hwnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam
)
{
    // Explorer restarted: put the tray icon back.
    if (taskbar_created_msg && msg == taskbar_created_msg) {
        tray_readd();
        return 0;
    }

    switch (msg)
    {
        case WM_COMMAND:
            // Menu commands sent as messages (the menu itself returns its
            // choice directly; this lets other code use them too).
            run_menu_command(hwnd, LOWORD(wParam));
            return 0;

        case WM_HUD_SHOW:
            // The app was launched again (e.g. pinned taskbar icon):
            // make sure the HUD is visible instead of starting a 2nd copy.
            set_hud_visible(hwnd, TRUE);
            return 0;

        case WM_TRAYICON:
            // Something happened on the tray icon. lParam says what.
            switch (LOWORD(lParam)) {
                case WM_LBUTTONUP:          // left-click: show / hide
                    set_hud_visible(hwnd, !IsWindowVisible(hwnd));
                    break;
                case WM_RBUTTONUP:          // right-click: menu
                case WM_CONTEXTMENU:
                    show_context_menu(hwnd);
                    break;
            }
            return 0;

        case WM_CREATE:
            SetTimer(hwnd, HUD_TIMER_ID, HUD_REFRESH_MS, NULL);
            SetTimer(hwnd, LAYER_TIMER_ID, LAYER_CHECK_MS, NULL);
            return 0;

        case WM_TIMER:
            if (wParam == HUD_TIMER_ID) {
                collect_data(FALSE);
                if (!in_size_move) {
                    fit_height(hwnd);                // rows may have changed
                }
                /*
                 * Only redraw if you can actually see the HUD. Behind a
                 * full-screen app it would be wasted work; we catch up
                 * within 250 ms of it becoming visible (below).
                 */
                if (IsWindowVisible(hwnd) && !desktop_is_covered(hwnd)) {
                    InvalidateRect(hwnd, NULL, FALSE);   // triggers WM_PAINT
                    display_stale = FALSE;
                } else {
                    display_stale = TRUE;
                }
            } else if (wParam == LAYER_TIMER_ID && IsWindowVisible(hwnd)) {
                desktop_update_layer(hwnd);          // backup check
                if (display_stale && !desktop_is_covered(hwnd)) {
                    InvalidateRect(hwnd, NULL, FALSE);   // just uncovered
                    display_stale = FALSE;
                }
            }
            return 0;

        case WM_PAINT:
            paint(hwnd);
            return 0;

        case WM_ERASEBKGND:
            return 1;   // we paint the whole window ourselves

        case WM_NCHITTEST:
            return hit_test(hwnd, lParam);   // edges resize, the rest moves

        case WM_GETMINMAXINFO:
        {
            // Limits for how small / large you can drag the HUD.
            MINMAXINFO *limits = (MINMAXINFO *)lParam;
            int widest = max_width();
            limits->ptMinTrackSize.x = HUD_MIN_WIDTH;
            limits->ptMinTrackSize.y = height_for_width(HUD_MIN_WIDTH);
            limits->ptMaxTrackSize.x = widest;
            limits->ptMaxTrackSize.y = height_for_width(widest);
            return 0;
        }

        case WM_SIZING:
        {
            /*
             * While resizing with the mouse, keep the proportions: the
             * height follows the width. Dragging the top/bottom edge
             * changes the width instead (growing to the left).
             */
            RECT *r = (RECT *)lParam;
            int width = r->right - r->left;

            if (wParam == WMSZ_TOP || wParam == WMSZ_BOTTOM) {
                width = (int)((double)(r->bottom - r->top) * HUD_BASE_WIDTH /
                              hud_base_height(&data) + 0.5);
            }
            if (width < HUD_MIN_WIDTH) width = HUD_MIN_WIDTH;
            if (width > max_width())   width = max_width();
            int height = height_for_width(width);

            /*
             * Dragging a top/bottom edge also changes the width: it grows
             * to the left, unless it's locked in place away from the right
             * edge. Dragging a left/right edge also changes the height: it
             * grows downward, unless it's locked to the bottom.
             */
            BOOL locked = settings.position_locked;
            BOOL move_left = (wParam == WMSZ_LEFT || wParam == WMSZ_TOPLEFT ||
                              wParam == WMSZ_BOTTOMLEFT) ||
                             ((wParam == WMSZ_TOP || wParam == WMSZ_BOTTOM) &&
                              (!locked || resize_anchor_right));
            BOOL move_top  = (wParam == WMSZ_TOP || wParam == WMSZ_TOPLEFT ||
                              wParam == WMSZ_TOPRIGHT) ||
                             ((wParam == WMSZ_LEFT || wParam == WMSZ_RIGHT) &&
                              locked && resize_anchor_bottom);

            if (move_left) {
                r->left = r->right - width;
            } else {
                r->right = r->left + width;
            }
            if (move_top) {
                r->top = r->bottom - height;
            } else {
                r->bottom = r->top + height;
            }
            return TRUE;
        }

        case WM_SIZE:
            // Size changed: re-cut the rounded shape (Windows 10 only;
            // Windows 11 rounds the corners itself) and redraw.
            if (!system_corners) {
                update_shape(hwnd, LOWORD(lParam), HIWORD(lParam));
            }
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;

        case WM_ENTERSIZEMOVE:
            desktop_set_dragging(TRUE);      // drag started
            in_size_move = TRUE;
            get_anchors(hwnd, &resize_anchor_right, &resize_anchor_bottom);
            return 0;

        case WM_EXITSIZEMOVE:
        {
            desktop_set_dragging(FALSE);     // drag/resize finished
            in_size_move = FALSE;
            desktop_update_layer(hwnd);      // fix the layer once

            // If the size or position changed, remember it for next time.
            RECT rc;
            GetWindowRect(hwnd, &rc);
            int width = rc.right - rc.left;
            int height = rc.bottom - rc.top;
            if (width != settings.width || height != settings.height ||
                !settings.has_position ||
                rc.left != settings.x || rc.top != settings.y) {
                settings.width = width;
                settings.height = height;
                remember_position(hwnd);
                config_save(&settings);
            }
            return 0;
        }

        case WM_WINDOWPOSCHANGING:
            // Keep the HUD below other apps (unless topmost mode is on).
            desktop_on_pos_changing((WINDOWPOS *)lParam);
            return 0;

        /*
         * Right-click. Because WM_NCHITTEST says the whole window is a
         * title bar, right-clicks arrive as "non-client" (NC) messages.
         * Swallow the button-down (otherwise Windows starts its own
         * title-bar handling) and show our menu on button-up.
         */
        case WM_NCRBUTTONDOWN:
            return 0;

        case WM_NCRBUTTONUP:
        case WM_RBUTTONUP:
        case WM_CONTEXTMENU:
            show_context_menu(hwnd);
            return 0;

        case WM_DISPLAYCHANGE:
            snap_to_corner(hwnd);            // resolution changed
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;

        case WM_SETTINGCHANGE:
            if (wParam == SPI_SETWORKAREA && !in_size_move) {
                snap_to_corner(hwnd);        // taskbar moved or resized
            }
            return 0;

        case WM_CLOSE:
            DestroyWindow(hwnd);
            return 0;

        case WM_DESTROY:
            tray_remove();
            if (foreground_hook) {
                UnhookWinEvent(foreground_hook);
                foreground_hook = NULL;
            }
            KillTimer(hwnd, HUD_TIMER_ID);
            KillTimer(hwnd, LAYER_TIMER_ID);
            gpu_shutdown();
            PostQuitMessage(0);
            return 0;
    }

    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

HWND window_create(HINSTANCE instance, int show_command)
{
    (void)show_command;   // we always show without stealing focus

    const wchar_t CLASS_NAME[] = HUD_CLASS_NAME;

    WNDCLASSEXW wc = {0};
    wc.cbSize = sizeof(WNDCLASSEXW);
    wc.lpfnWndProc = WndProc;
    wc.hInstance = instance;
    wc.lpszClassName = CLASS_NAME;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hbrBackground = NULL;

    // Load the icon embedded in the .exe (src/app.rc) at the two sizes
    // Windows wants. LR_SHARED: Windows frees them for us on exit.
    icon_large = (HICON)LoadImageW(
        instance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_SHARED);
    icon_small = (HICON)LoadImageW(
        instance, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_SHARED);

    wc.hIcon = icon_large;
    wc.hIconSm = icon_small;

    if (!RegisterClassExW(&wc)) {
        if (GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
            return NULL;
        }
    }

    /*
     * Start in the top-right corner of the "work area": the part of the
     * main screen not covered by the taskbar (wherever the taskbar is).
     */
    RECT work = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);

    /*
     * Load remembered settings, then sanity-check the size: keep it within
     * the resize limits and make sure it fits on the screen (the file could
     * be hand-edited, or the screen could have changed).
     */
    config_load(&settings);

    // First readings: which rows exist decides the height.
    collect_data(TRUE);

    int max_w = max_width() - HUD_MARGIN_RIGHT;
    if (settings.width < HUD_MIN_WIDTH) settings.width = HUD_MIN_WIDTH;
    if (settings.width > max_w)         settings.width = max_w;
    settings.height = height_for_width(settings.width);

    // Default spot: top-right corner, using the remembered width.
    // Right edge = right edge of the work area (where the taskbar starts).
    int start_x = work.right - settings.width - HUD_MARGIN_RIGHT;
    int start_y = work.top + HUD_MARGIN_TOP;

    /*
     * Where it was last time, if that's still on a screen (a monitor may
     * have been unplugged). Nudge it fully inside that screen's work area.
     */
    if (settings.has_position) {
        RECT saved = { settings.x, settings.y,
                       settings.x + settings.width, settings.y + settings.height };
        HMONITOR monitor = MonitorFromRect(&saved, MONITOR_DEFAULTTONULL);
        MONITORINFO info;
        info.cbSize = sizeof(info);
        if (monitor && GetMonitorInfoW(monitor, &info)) {
            RECT area = info.rcWork;
            int x = settings.x, y = settings.y;
            if (x + settings.width > area.right)   x = area.right - settings.width;
            if (y + settings.height > area.bottom) y = area.bottom - settings.height;
            if (x < area.left) x = area.left;
            if (y < area.top)  y = area.top;
            start_x = x;
            start_y = y;
            work = area;                 // the screen it was on
        }
    }

    // Locked to a corner: go to that corner (the screen size or taskbar
    // may have changed since last time).
    if (settings.position_locked && settings.corner != HUD_CORNER_NONE) {
        POINT p = corner_position(settings.corner, work,
                                  settings.width, settings.height);
        start_x = p.x;
        start_y = p.y;
    }

    HWND hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW |   // hidden from taskbar and Alt+Tab
        WS_EX_NOACTIVATE,    // clicking it doesn't steal focus
        CLASS_NAME,
        L"Mezzanine",
        WS_POPUP,            // no border, no title bar
        start_x, start_y,
        settings.width, settings.height,
        NULL, NULL, instance, NULL
    );

    if (!hwnd) {
        return NULL;
    }

    // Glass: blur whatever is behind the HUD.
    glass_enabled = glass_enable_blur(hwnd);

    /*
     * Rounded corners. Windows 11 can round them for us (smooth edges).
     * On Windows 10 we cut the window into a rounded rectangle ourselves
     * (re-done in WM_SIZE whenever the size changes).
     */
    system_corners = glass_round_corners(hwnd);
    if (system_corners) {
        /*
         * Windows already sent WM_SIZE while creating the window (before
         * we knew Windows 11 would round the corners), so a cut-out shape
         * was applied at the starting size. Remove it: otherwise it never
         * follows later resizes and clips everything outside it.
         */
        SetWindowRgn(hwnd, NULL, FALSE);
    } else {
        update_shape(hwnd, settings.width, settings.height);
    }

    hud_window = hwnd;

    // Sit on the desktop layer: above the wallpaper, below apps.
    // (or above everything, if "Always on top" was on last time).
    desktop_set_topmost(hwnd, settings.always_on_top);

    // Get notified when the active window changes (Win+D, Alt+Tab, ...).
    foreground_hook = SetWinEventHook(
        EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND,
        NULL, on_foreground_change,
        0, 0,
        WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS
    );

    ShowWindow(hwnd, SW_SHOWNOACTIVATE);
    UpdateWindow(hwnd);

    // Tray icon: left-click shows/hides the HUD, right-click opens the menu.
    taskbar_created_msg = RegisterWindowMessageW(L"TaskbarCreated");
    tray_add(hwnd, icon_small, L"Mezzanine");

    return hwnd;
}
