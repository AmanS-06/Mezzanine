#ifndef DISK_H
#define DISK_H

#include <windows.h>

#define DISK_MAX_DRIVES 8

/* Space on each internal drive (C:, D:, ...). */
typedef struct {
    int count;
    struct {
        wchar_t letter;          /* L'C', L'D', ... */
        double  used_gb;
        double  total_gb;
        double  usage_percent;
    } drives[DISK_MAX_DRIVES];
} DiskInfo;

DiskInfo disk_get_info(void);

#endif
