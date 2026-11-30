#include <windows.h>

#include "disk.h"

DiskInfo disk_get_info(void)
{
    DiskInfo info = {0};
    DWORD drives = GetLogicalDrives();   /* bit 0 = A:, bit 1 = B:, ... */

    for (int i = 0; i < 26 && info.count < DISK_MAX_DRIVES; i++) {
        if (!(drives & (1u << i))) continue;

        wchar_t root[4] = { (wchar_t)(L'A' + i), L':', L'\\', L'\0' };

        /* Internal drives only (skips USB sticks, DVD drives, network). */
        if (GetDriveTypeW(root) != DRIVE_FIXED) continue;

        ULARGE_INTEGER free_bytes, total_bytes;
        if (!GetDiskFreeSpaceExW(root, NULL, &total_bytes, &free_bytes) ||
            total_bytes.QuadPart == 0) {
            continue;
        }

        double gb = 1024.0 * 1024.0 * 1024.0;
        double total = total_bytes.QuadPart / gb;
        double used = (total_bytes.QuadPart - free_bytes.QuadPart) / gb;

        info.drives[info.count].letter = root[0];
        info.drives[info.count].total_gb = total;
        info.drives[info.count].used_gb = used;
        info.drives[info.count].usage_percent = used * 100.0 / total;
        info.count++;
    }
    return info;
}
