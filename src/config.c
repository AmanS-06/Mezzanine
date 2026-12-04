#include <windows.h>
#include <wchar.h>
#include <stdlib.h>

#include "config.h"

#define SECTION L"HUD"

/* Settings folder inside %APPDATA%. */
#define APP_FOLDER L"Mezzanine"

/* Where settings were kept before the app was renamed to Mezzanine. */
#define OLD_APP_FOLDER L"DesktopHUD"

/* Build "%APPDATA%\<folder>[\settings.ini]". Returns FALSE if %APPDATA% is missing. */
static BOOL build_path(wchar_t *path, DWORD size, const wchar_t *folder_name,
                       BOOL with_file)
{
    wchar_t appdata[MAX_PATH];
    DWORD length = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);

    if (length == 0 || length >= MAX_PATH) {
        return FALSE;
    }

    _snwprintf(path, size - 1,
               with_file ? L"%ls\\%ls\\settings.ini" : L"%ls\\%ls",
               appdata, folder_name);
    path[size - 1] = L'\0';
    return TRUE;
}

/* Full path to settings.ini (optionally creating its folder). */
static BOOL get_settings_path(wchar_t *path, DWORD size, BOOL create_folder)
{
    if (create_folder) {
        wchar_t folder[MAX_PATH];
        if (build_path(folder, MAX_PATH, APP_FOLDER, FALSE)) {
            CreateDirectoryW(folder, NULL);   // fine if it already exists
        }
    }
    return build_path(path, size, APP_FOLDER, TRUE);
}

/*
 * First run after the rename: copy the old settings over so nothing is
 * lost. The old file is left where it was (harmless, and a backup).
 */
static void migrate_old_settings(const wchar_t *new_path)
{
    if (GetFileAttributesW(new_path) != INVALID_FILE_ATTRIBUTES) {
        return;   // already have Mezzanine settings
    }

    wchar_t old_path[MAX_PATH];
    if (!build_path(old_path, MAX_PATH, OLD_APP_FOLDER, TRUE) ||
        GetFileAttributesW(old_path) == INVALID_FILE_ATTRIBUTES) {
        return;   // nothing to migrate
    }

    wchar_t path[MAX_PATH];
    if (get_settings_path(path, MAX_PATH, TRUE)) {   // creates the folder
        CopyFileW(old_path, path, TRUE);
    }
}

/* Read a #RRGGBB color. Missing or malformed -> keep `fallback`. */
static COLORREF read_color(const wchar_t *key, COLORREF fallback, const wchar_t *path)
{
    wchar_t text[32];
    GetPrivateProfileStringW(SECTION, key, L"", text, 32, path);

    const wchar_t *hex = (text[0] == L'#') ? text + 1 : text;
    if (wcslen(hex) != 6) {
        return fallback;
    }

    wchar_t *end = NULL;
    unsigned long value = wcstoul(hex, &end, 16);
    if (!end || *end != L'\0') {
        return fallback;
    }

    return RGB((value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF);
}

void config_load(HudSettings *settings)
{
    wchar_t path[MAX_PATH];

    if (!get_settings_path(path, MAX_PATH, FALSE)) {
        return;   // keep defaults
    }
    migrate_old_settings(path);

    /* Each read falls back to the current (default) value if missing. */
    settings->width  = GetPrivateProfileIntW(SECTION, L"Width",  settings->width,  path);
    settings->height = GetPrivateProfileIntW(SECTION, L"Height", settings->height, path);
    settings->size_locked =
        GetPrivateProfileIntW(SECTION, L"SizeLocked", settings->size_locked, path) != 0;
    settings->always_on_top =
        GetPrivateProfileIntW(SECTION, L"AlwaysOnTop", settings->always_on_top, path) != 0;
    settings->position_locked =
        GetPrivateProfileIntW(SECTION, L"PositionLocked", settings->position_locked, path) != 0;

    int corner = GetPrivateProfileIntW(SECTION, L"Corner", settings->corner, path);
    settings->corner = (corner >= HUD_CORNER_TOP_RIGHT && corner <= HUD_CORNER_BOTTOM_LEFT)
                       ? corner : HUD_CORNER_NONE;

    /* Position: only used if both X and Y are in the file. */
    const int MISSING = -1000000;
    int x = GetPrivateProfileIntW(SECTION, L"X", MISSING, path);
    int y = GetPrivateProfileIntW(SECTION, L"Y", MISSING, path);
    if (x != MISSING && y != MISSING) {
        settings->x = x;
        settings->y = y;
        settings->has_position = TRUE;
    }

    HudStyle *style = &settings->style;

    int theme = GetPrivateProfileIntW(SECTION, L"Theme", style->theme, path);
    if (theme == HUD_THEME_LIGHT || theme == HUD_THEME_CUSTOM) {
        style->theme = theme;
    } else {
        style->theme = HUD_THEME_DARK;
    }

    style->background = read_color(L"Background", style->background, path);
    style->accent     = read_color(L"Accent",     style->accent,     path);

    int opacity = GetPrivateProfileIntW(SECTION, L"Opacity", style->opacity, path);
    if (opacity < 10)  opacity = 10;     // fully clear would hide the text panel
    if (opacity > 100) opacity = 100;
    style->opacity = opacity;

    settings->show_gpu =
        GetPrivateProfileIntW(SECTION, L"ShowGpu", settings->show_gpu, path) != 0;
    settings->show_network =
        GetPrivateProfileIntW(SECTION, L"ShowNetwork", settings->show_network, path) != 0;
    settings->show_disk =
        GetPrivateProfileIntW(SECTION, L"ShowDisk", settings->show_disk, path) != 0;
}

static void write_int(const wchar_t *key, int value, const wchar_t *path)
{
    wchar_t text[16];
    _snwprintf(text, 15, L"%d", value);
    text[15] = L'\0';
    WritePrivateProfileStringW(SECTION, key, text, path);
}

/* Colors are saved as #RRGGBB (like in web/design tools). */
static void write_color(const wchar_t *key, COLORREF color, const wchar_t *path)
{
    wchar_t text[16];
    _snwprintf(text, 15, L"#%02X%02X%02X",
               GetRValue(color), GetGValue(color), GetBValue(color));
    text[15] = L'\0';
    WritePrivateProfileStringW(SECTION, key, text, path);
}

void config_save(const HudSettings *settings)
{
    wchar_t path[MAX_PATH];

    if (!get_settings_path(path, MAX_PATH, TRUE)) {
        return;
    }

    write_int(L"Width",       settings->width,         path);
    write_int(L"Height",      settings->height,        path);
    write_int(L"SizeLocked",  settings->size_locked,   path);
    write_int(L"AlwaysOnTop", settings->always_on_top, path);
    write_int(L"PositionLocked", settings->position_locked, path);
    write_int(L"Corner",      settings->corner,        path);
    if (settings->has_position) {
        write_int(L"X", settings->x, path);
        write_int(L"Y", settings->y, path);
    }
    write_int(L"Theme",       settings->style.theme,   path);
    write_color(L"Background", settings->style.background, path);
    write_color(L"Accent",     settings->style.accent,     path);
    write_int(L"Opacity",     settings->style.opacity, path);
    write_int(L"ShowGpu",     settings->show_gpu,      path);
    write_int(L"ShowNetwork", settings->show_network,  path);
    write_int(L"ShowDisk",    settings->show_disk,     path);
}
